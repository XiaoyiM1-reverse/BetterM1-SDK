#include "bsp/m1_usb.h"

#include <stddef.h>
#include <string.h>

#define EP_IN 0x80u
#define BUS_EVENTS (M1_USB_BUS_RESET | M1_USB_BUS_UNPLUG | M1_USB_BUS_SETUP | \
                    M1_USB_BUS_SUSPEND | M1_USB_BUS_RESUME)

static uint32_t rd(m1_usb_t *d, uint32_t reg)
{
    return d->io.read(d->io.ctx, reg);
}

static void wr(m1_usb_t *d, uint32_t reg, uint32_t value)
{
    d->io.write(d->io.ctx, reg, value);
}

static bool ready(const m1_usb_t *d)
{
    return d && d->initialized && d->io.exclusive && d->io.simulation;
}

static bool valid_ep(uint8_t ep)
{
    return (ep & ~EP_IN) <= M1_USB_EP_MAX;
}

/* EP0 directions share a single transaction and stall state. */
static unsigned lookup(const m1_usb_t *d, uint8_t ep)
{
    if (ready(d) && valid_ep(ep)) {
        if (!(ep & ~EP_IN)) return 0;
        for (unsigned i = 1; i < M1_USB_CHANNELS; ++i)
            if (d->channels[i].ep == ep) return i;
    }
    return M1_USB_CHANNELS;
}

static uint8_t *slot(m1_usb_t *d, unsigned i)
{
    uintptr_t pad = (0u - (uintptr_t)d->slots) & 31u;
    return d->slots + pad + i * M1_USB_MPS;
}

static void route(m1_usb_t *d, unsigned i)
{
    const m1_usb_channel_t *c = &d->channels[i];
    wr(d, M1_USB_ROUTE(i), (i ? c->ep : 0u) | ((uint32_t)c->type << 16) |
       (c->stalled ? M1_USB_STALL : M1_USB_RESET_TOGGLE));
}

static void release_slot(m1_usb_t *d, unsigned i)
{
    if (!(d->channels[i].ep & EP_IN))
        d->io.invalidate(d->io.ctx, slot(d, i));
}

/* A failed stop must not make the slot available, even on reset or timeout.
 * A stopped OUT packet is discarded, never copied into the user buffer. */
static bool stop(m1_usb_t *d, unsigned i, m1_usb_result_t result)
{
    m1_usb_channel_t *c = &d->channels[i];
    if (!i) d->address_pending = false;
    if (!c->busy) return true;
    if (c->deferred) {
        /* The previous DMA is complete and the next packet has not started. */
        c->busy = c->deferred = false;
        c->buffer = NULL;
        return true;
    }
    c->stopping = true;
    c->stop_result = result;
    if (!d->io.stop(d->io.ctx, (uint8_t)i)) return false;
    /* Zero tag denotes a rejected mapping: no cache handoff or START. */
    if (c->tag) {
        uint32_t mask = M1_USB_DONE(i) | M1_USB_ERR(i);
        uint32_t pending = rd(d, M1_USB_DISGR3) & mask;
        if (pending) wr(d, M1_USB_DISGR3, pending);
        release_slot(d, i);
    }
    c->busy = c->stopping = false;
    c->buffer = NULL;
    return true;
}

bool m1_usb_cancel(m1_usb_t *d, uint8_t ep)
{
    unsigned i = lookup(d, ep);
    return i < M1_USB_CHANNELS && stop(d, i, M1_USB_OK);
}

bool m1_usb_open(m1_usb_t *d, uint8_t ep, m1_usb_type_t type, uint16_t mps)
{
    if (!ready(d) || !valid_ep(ep) || !mps || mps > M1_USB_MPS) return false;
    if (!(ep & ~EP_IN)) return type == M1_USB_CONTROL && mps == M1_USB_MPS;
    if (type == M1_USB_BULK) {
        if (mps < 8 || (mps & (mps - 1))) return false;
    } else if (type != M1_USB_INTERRUPT) return false;
    if (lookup(d, ep) != M1_USB_CHANNELS) return false;
    for (unsigned i = 1; i < M1_USB_CHANNELS; ++i) {
        m1_usb_channel_t *c = &d->channels[i];
        if (c->ep) continue;
        c->ep = ep;
        c->type = (uint8_t)type;
        c->mps = (uint8_t)mps;
        wr(d, M1_USB_MPS_REG(ep), mps);
        route(d, i);
        return true;
    }
    return false;
}

bool m1_usb_close(m1_usb_t *d, uint8_t ep)
{
    unsigned i = lookup(d, ep);
    if (!i || i >= M1_USB_CHANNELS || !stop(d, i, M1_USB_OK)) return false;
    wr(d, M1_USB_ROUTE(i), 0);
    wr(d, M1_USB_MPS_REG(ep), 0);
    d->channels[i] = (m1_usb_channel_t){0};
    return true;
}

bool m1_usb_close_all(m1_usb_t *d)
{
    if (!ready(d)) return false;
    bool ok = true;
    for (unsigned i = 1; i < M1_USB_CHANNELS; ++i) {
        uint8_t ep = d->channels[i].ep;
        if (ep && !m1_usb_close(d, ep)) ok = false;
    }
    return ok;
}

bool m1_usb_stall(m1_usb_t *d, uint8_t ep, bool stalled)
{
    unsigned i = lookup(d, ep);
    if (i >= M1_USB_CHANNELS || !stop(d, i, M1_USB_OK)) return false;
    d->channels[i].stalled = stalled;
    route(d, i);
    return true;
}

static bool reset(m1_usb_t *d)
{
    bool control = m1_usb_stall(d, 0, false);
    if (!m1_usb_close_all(d) || !control) return false;
    d->suspended = false;
    wr(d, M1_USB_ADDRESS, 0);
    return true;
}

bool m1_usb_init(m1_usb_t *d, const m1_usb_io_t *io, uint32_t timeout_ms,
                 m1_usb_notify_t notify, void *user)
{
    if (!d || d->initialized || !io || !io->simulation || !io->exclusive ||
        !io->read || !io->write || !io->millis || !io->map || !io->stop ||
        !io->prepare || !io->invalidate || !notify || !timeout_ms ||
        timeout_ms > INT32_MAX) return false;
    /* Preserve the packet generation across deinit/init of the same object. */
    uint32_t sequence = d->sequence;
    m1_usb_io_t copy = *io;
    memset(d, 0, sizeof(*d));
    d->io = copy;
    d->sequence = sequence;
    d->notify = notify;
    d->user = user;
    d->timeout_ms = timeout_ms;
    d->channels[0].mps = M1_USB_MPS;
    d->initialized = true;
    wr(d, M1_USB_CONNECT, 0);
    uint32_t bus = rd(d, M1_USB_BUS) & BUS_EVENTS;
    if (bus) wr(d, M1_USB_BUS, bus);
    uint32_t pending = rd(d, M1_USB_DISGR3) & 0x1f1fu;
    if (pending) wr(d, M1_USB_DISGR3, pending);
    for (unsigned i = 1; i < M1_USB_CHANNELS; ++i) wr(d, M1_USB_ROUTE(i), 0);
    return reset(d);
}

bool m1_usb_connect(m1_usb_t *d, bool on)
{
    if (!ready(d)) return false;
    if (on) {
        for (unsigned i = 0; i < M1_USB_CHANNELS; ++i)
            if (d->channels[i].stopping) return false;
    }
    d->connected = on;
    wr(d, M1_USB_CONNECT, on ? 1u : 0u);
    return on || reset(d);
}

bool m1_usb_deinit(m1_usb_t *d)
{
    if (!m1_usb_connect(d, false)) return false;
    d->initialized = d->irq_enabled = false;
    return true;
}

void m1_usb_irq_enable(m1_usb_t *d, bool on)
{
    if (ready(d)) d->irq_enabled = on;
}

static bool start_packet(m1_usb_t *d, unsigned i)
{
    m1_usb_channel_t *c = &d->channels[i];
    uint8_t *bounce = slot(d, i);
    uint32_t bus;
    if (!d->io.map(d->io.ctx, (uint8_t)i, bounce, &bus)) return false;
    if ((bus & 31u) || bus > UINT32_MAX - (M1_USB_MPS - 1u)) {
        /* A first packet rejected synchronously has no completion event.
         * For an accepted transfer, defer its error until stop succeeds. */
        m1_usb_result_t result = c->busy ? M1_USB_ERROR : M1_USB_OK;
        c->tag = 0;
        c->busy = true;
        stop(d, i, result);
        return false;
    }
    bool in = (c->ep & EP_IN) != 0;
    uint16_t left = c->total - c->actual;
    c->packet = left > c->mps ? c->mps : (uint8_t)left;
    if (in && c->packet) memcpy(bounce, c->buffer + c->actual, c->packet);
    d->io.prepare(d->io.ctx, bounce, in);
    if (++d->sequence == 0) ++d->sequence;
    c->tag = d->sequence;
    c->started = d->io.millis(d->io.ctx);
    c->busy = true;
    wr(d, M1_USB_PS2(i), bus);
    wr(d, M1_USB_TAG(i), c->tag);
    wr(d, M1_USB_PS1(i), ((uint32_t)c->packet << 8) |
       (in ? M1_USB_IN : 0u) | M1_USB_START);
    return true;
}

bool m1_usb_xfer(m1_usb_t *d, uint8_t ep, uint8_t *buffer, uint16_t length)
{
    unsigned i = lookup(d, ep);
    if (i >= M1_USB_CHANNELS || !d->connected || d->suspended ||
        (length && !buffer)) return false;
    m1_usb_channel_t *c = &d->channels[i];
    if (c->busy || c->stalled) return false;
    uint32_t blocked = M1_USB_BUS_RESET | M1_USB_BUS_UNPLUG | M1_USB_BUS_SUSPEND;
    if (!i) blocked |= M1_USB_BUS_SETUP;
    if (rd(d, M1_USB_BUS) & blocked) return false;
    c->ep = ep;
    c->buffer = buffer;
    c->total = length;
    c->actual = 0;
    if (start_packet(d, i)) return true;
    c->buffer = NULL;
    return false;
}

bool m1_usb_set_address(m1_usb_t *d, uint8_t address)
{
    if (address > 127 || !m1_usb_xfer(d, EP_IN, NULL, 0)) return false;
    d->pending_address = address;
    d->address_pending = true;
    return true;
}

static void finish(m1_usb_t *d, unsigned i, m1_usb_result_t result, bool isr)
{
    m1_usb_channel_t *c = &d->channels[i];
    c->busy = false;
    c->buffer = NULL;
    if (!i && d->address_pending) {
        d->address_pending = false;
        if (result == M1_USB_OK) wr(d, M1_USB_ADDRESS, d->pending_address);
    }
    m1_usb_event_t event = { .type = M1_USB_XFER, .ep = c->ep,
                             .actual = c->actual, .result = result };
    d->notify(d->user, &event, isr);
}

static void packet_event(m1_usb_t *d, unsigned i, uint32_t flags, bool isr)
{
    m1_usb_channel_t *c = &d->channels[i];
    uint32_t tag = rd(d, M1_USB_RESULT_TAG(i));
    uint32_t actual = rd(d, M1_USB_ACTUAL(i));
    wr(d, M1_USB_DISGR3, flags);
    if (!c->busy || c->stopping || c->deferred || c->tag != tag) return;
    bool in = (c->ep & EP_IN) != 0;
    if ((flags & M1_USB_ERR(i)) || actual > c->packet || (in && actual != c->packet)) {
        if (stop(d, i, M1_USB_ERROR)) finish(d, i, M1_USB_ERROR, isr);
        return;
    }
    /* A fabricated DONE while START is asserted cannot transfer ownership. */
    if (rd(d, M1_USB_PS1(i)) & M1_USB_START) return;
    release_slot(d, i);
    if (!in && actual) memcpy(c->buffer + c->actual, slot(d, i), actual);
    c->actual += (uint16_t)actual;
    if (c->actual == c->total || actual < c->packet) finish(d, i, M1_USB_OK, isr);
    else if (d->suspended) c->deferred = true;
    else if (!start_packet(d, i) && !c->stopping) finish(d, i, M1_USB_ERROR, isr);
}

static void suspend_bus(m1_usb_t *d, bool suspended, bool isr)
{
    if (d->suspended == suspended) return;
    d->suspended = suspended;
    uint32_t now = d->io.millis(d->io.ctx);
    m1_usb_event_t event = { .type = suspended ? M1_USB_SUSPEND : M1_USB_RESUME };
    d->notify(d->user, &event, isr);
    if (suspended) {
        d->suspended_at = now;
        return;
    }
    for (unsigned i = 0; i < M1_USB_CHANNELS; ++i) {
        m1_usb_channel_t *c = &d->channels[i];
        if (!c->busy) continue;
        c->started += now - d->suspended_at;
        if (!c->deferred) continue;
        c->deferred = false;
        if (!start_packet(d, i) && !c->stopping) finish(d, i, M1_USB_ERROR, isr);
    }
}

/* Bus events preempt the same snapshot's completion bits. Leave the bus
 * status latched on a failed stop so the next service can finish teardown. */
static bool bus_events(m1_usb_t *d, uint32_t bus, bool isr)
{
    m1_usb_event_t event = {0};
    if (bus & (M1_USB_BUS_RESET | M1_USB_BUS_UNPLUG)) {
        bool unplug = (bus & M1_USB_BUS_UNPLUG) != 0;
        if (!(unplug ? m1_usb_connect(d, false) : reset(d))) return false;
        wr(d, M1_USB_BUS, bus);
        event.type = unplug ? M1_USB_UNPLUG : M1_USB_RESET;
        d->notify(d->user, &event, isr);
        return true;
    }
    if (bus & M1_USB_BUS_SETUP) {
        if (!m1_usb_stall(d, 0, false)) return false;
        event.type = M1_USB_SETUP;
        for (unsigned j = 0; j < 2; ++j) {
            uint32_t word = rd(d, j ? M1_USB_SETUP_HI : M1_USB_SETUP_LO);
            for (unsigned k = 0; k < 4; ++k)
                event.setup[j * 4 + k] = (uint8_t)(word >> (8 * k));
        }
    }
    wr(d, M1_USB_BUS, bus);
    if (bus & M1_USB_BUS_SETUP) d->notify(d->user, &event, isr);
    if (bus & (M1_USB_BUS_SUSPEND | M1_USB_BUS_RESUME))
        suspend_bus(d, !(bus & M1_USB_BUS_RESUME), isr);
    return true;
}

static void service(m1_usb_t *d, bool isr)
{
    uint32_t bus = rd(d, M1_USB_BUS) & BUS_EVENTS;
    if (bus && !bus_events(d, bus, isr)) return;
    uint32_t pending = rd(d, M1_USB_DISGR3);
    for (unsigned i = 0; i < M1_USB_CHANNELS; ++i) {
        uint32_t flags = pending & (M1_USB_DONE(i) | M1_USB_ERR(i));
        if (flags) packet_event(d, i, flags, isr);
    }
    if (isr) return;
    uint32_t now = d->io.millis(d->io.ctx);
    for (unsigned i = 0; i < M1_USB_CHANNELS; ++i) {
        m1_usb_channel_t *c = &d->channels[i];
        if (!c->busy) continue;
        m1_usb_result_t result = M1_USB_TIMEOUT;
        if (c->stopping) {
            result = c->stop_result;
            if (result == M1_USB_OK) continue;
        } else if (d->suspended || now - c->started < d->timeout_ms) continue;
        if (stop(d, i, result)) finish(d, i, result, false);
    }
}

void m1_usb_irq(m1_usb_t *d)
{
    if (ready(d) && d->irq_enabled) service(d, true);
}

void m1_usb_poll(m1_usb_t *d)
{
    if (ready(d)) service(d, false);
}
