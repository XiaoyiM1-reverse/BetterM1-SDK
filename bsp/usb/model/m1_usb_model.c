#include "m1_usb_model.h"
#include <string.h>

/* Decode the candidate layout independently of the BSP's register macros.
 * 0x400+ is a synthetic test interface, not part of the FOTG210 reference. */
enum { CHANNELS = 5, SLOT = 64, BASE = 0x10000, STALL = 0x100,
       RESET = 1, SETUP = 2, UNPLUG = 4, SUSPEND = 8, RESUME = 16 };

static uint32_t read_reg(void *ctx, uint32_t off)
{
    m1_usb_model_t *m = ctx;
    if ((off & 3u) == 0) {
        if (off >= 0x160 && off < 0x1a0) return m->mps[(off - 0x160) / 4];
        if (off >= 0x300 && off < 0x328) {
            usb_model_fifo_t *f = &m->fifo[(off - 0x300) / 8];
            return (off & 4) ? f->ps2 : f->ps1;
        }
        if (off >= 0x420 && off < 0x470) {
            usb_model_fifo_t *f = &m->fifo[(off - 0x420) / 16];
            switch (off & 15) {
            case 0: return f->route;
            case 4: return f->tag;
            case 8: return f->result_tag;
            default: return f->actual;
            }
        }
        switch (off) {
        case 0x328: return m->status;
        case 0x400: return m->bus;
        case 0x404: return m->setup[0];
        case 0x408: return m->setup[1];
        case 0x40c: return m->address;
        case 0x410: return m->connected;
        }
    }
    ++m->faults;
    return 0;
}

static void start(m1_usb_model_t *m, unsigned ch, uint32_t value)
{
    usb_model_fifo_t *f = &m->fifo[ch];
    uint32_t limit = SLOT;
    if (ch) {
        unsigned ep = f->route & 0xff;
        unsigned number = ep & 0x7f;
        if (!number || number > 8 || f->in != ((ep & 0x80) != 0)) {
            ++m->faults;
            return;
        }
        limit = m->mps[(f->in ? 0 : 8) + number - 1];
    }
    if (!m->connected || m->unplugged || m->suspended || (f->route & STALL) ||
        !limit || limit > SLOT || (value >> 8) > limit ||
        (value & 0xff) != (f->in ? 3u : 1u) || f->phase != USB_TAGGED) {
        ++m->faults;
        return;
    }
    ++f->starts;
    f->ps1 = value;
    f->phase = USB_RUNNING;
}

static void write_reg(void *ctx, uint32_t off, uint32_t value)
{
    m1_usb_model_t *m = ctx;
    ++m->writes;
    if (off == 0x328 || off == 0x400) {
        uint32_t *p = off == 0x328 ? &m->status : &m->bus;
        if (m->clear == USB_MODEL_W1C) *p &= ~value;
        else if (m->clear == USB_MODEL_W0C) *p &= value;
        else ++m->faults;
        return;
    }
    if (off == 0x40c && value <= 127) { m->address = (uint8_t)value; return; }
    if (off == 0x410 && value <= 1) { m->connected = value != 0; return; }
    if (!(off & 3) && off >= 0x160 && off < 0x1a0 && value <= SLOT) {
        m->mps[(off - 0x160) / 4] = value;
        return;
    }
    if (!(off & 3) && off >= 0x300 && off < 0x328) {
        unsigned ch = (off - 0x300) / 8;
        usb_model_fifo_t *f = &m->fifo[ch];
        if (!(off & 4)) start(m, ch, value);
        else if (f->phase == USB_PREPARED && value == BASE + SLOT * ch) {
            f->ps2 = value;
            f->phase = USB_ADDRESSED;
        } else ++m->faults;
        return;
    }
    if (off >= 0x420 && off < 0x470) {
        usb_model_fifo_t *f = &m->fifo[(off - 0x420) / 16];
        if (!(off & 15) && f->phase == USB_IDLE) {
            if (value & 0x200) ++f->toggles;
            f->route = value & ~0x200u;
            return;
        }
        if ((off & 15) == 4 && f->phase == USB_ADDRESSED) {
            f->tag = value;
            f->phase = USB_TAGGED;
            return;
        }
    }
    ++m->faults;
}

static bool map_slot(void *ctx, uint8_t ch, uint8_t *slot, uint32_t *bus)
{
    m1_usb_model_t *m = ctx;
    if (ch >= CHANNELS || !slot || ((uintptr_t)slot & 31) || !bus ||
        m->fifo[ch].phase != USB_IDLE) {
        ++m->faults;
        return false;
    }
    if (m->fifo[ch].map_blocked) return false;
    for (unsigned i = 0; i < CHANNELS; ++i) {
        if (m->fifo[i].phase == USB_IDLE) continue;
        uintptr_t a = (uintptr_t)slot, b = (uintptr_t)m->fifo[i].cpu;
        if ((a > b ? a - b : b - a) < SLOT) { ++m->faults; return false; }
    }
    m->fifo[ch].cpu = slot;
    m->fifo[ch].phase = USB_MAPPED;
    *bus = BASE + SLOT * ch;
    return true;
}

static void prepare(void *ctx, uint8_t *slot, bool in)
{
    m1_usb_model_t *m = ctx;
    for (unsigned i = 0; i < CHANNELS; ++i) {
        usb_model_fifo_t *f = &m->fifo[i];
        if (f->phase != USB_MAPPED || f->cpu != slot) continue;
        memcpy(f->dma, slot, SLOT);
        ++m->prepares;
        f->in = in;
        f->phase = USB_PREPARED;
        return;
    }
    ++m->faults;
}

static void invalidate(void *ctx, uint8_t *slot)
{
    m1_usb_model_t *m = ctx;
    for (unsigned i = 0; i < CHANNELS; ++i) {
        usb_model_fifo_t *f = &m->fifo[i];
        if (f->phase != USB_NEEDS_INVALIDATE || f->cpu != slot) continue;
        memcpy(slot, f->dma, SLOT);
        ++m->invalidates;
        f->phase = USB_IDLE;
        return;
    }
    ++m->faults;
}

static void release(usb_model_fifo_t *f)
{
    f->ps1 &= ~1u;
    f->remaining = 0;
    f->phase = f->in ? USB_IDLE : USB_NEEDS_INVALIDATE;
}

static bool stop(void *ctx, uint8_t ch)
{
    m1_usb_model_t *m = ctx;
    if (ch >= CHANNELS) { ++m->faults; return false; }
    usb_model_fifo_t *f = &m->fifo[ch];
    ++f->stops;
    if (f->stop_blocked) return false;
    if (f->phase == USB_MAPPED) f->phase = USB_IDLE; /* no cache handoff yet */
    else if (f->phase == USB_RUNNING) release(f);
    return true;
}

static uint32_t millis(void *ctx) { return ((m1_usb_model_t *)ctx)->now; }

void m1_usb_model_init(m1_usb_model_t *m)
{
    memset(m, 0, sizeof *m);
    m->clear = USB_MODEL_W1C;
}

m1_usb_io_t m1_usb_model_io(m1_usb_model_t *m)
{
    m1_usb_io_t io = { m, m && m->clear == USB_MODEL_W1C, true,
                       read_reg, write_reg, millis, map_slot, prepare, invalidate, stop };
    return io;
}

bool m1_usb_model_reset(m1_usb_model_t *m)
{
    if (!m->connected) return false;
    m->unplugged = m->suspended = false;
    m->bus |= RESET;
    return true;
}

bool m1_usb_model_disconnect(m1_usb_model_t *m)
{
    if (!m->connected || m->unplugged) return false;
    m->unplugged = true;
    m->bus |= UNPLUG;
    return true;
}

bool m1_usb_model_suspend(m1_usb_model_t *m, bool suspended)
{
    if (!m->connected || m->unplugged || m->suspended == suspended) return false;
    m->suspended = suspended;
    m->bus |= suspended ? SUSPEND : RESUME;
    return true;
}

bool m1_usb_model_setup(m1_usb_model_t *m, const uint8_t setup[8])
{
    if (!m->connected || m->unplugged || m->suspended || !setup) return false;
    for (unsigned w = 0; w < 2; ++w) {
        m->setup[w] = 0;
        for (unsigned b = 0; b < 4; ++b)
            m->setup[w] |= (uint32_t)setup[w * 4 + b] << (8 * b);
    }
    m->bus |= SETUP;
    return true;
}

bool m1_usb_model_irq(m1_usb_model_t *m, unsigned ch, uint32_t tag,
                      uint32_t actual, bool done, bool error)
{
    if (ch >= CHANNELS || (!done && !error)) return false;
    m->fifo[ch].actual = actual;
    m->fifo[ch].result_tag = tag;
    m->status |= ((done ? 1u : 0u) | (error ? 0x100u : 0u)) << ch;
    return true;
}

static void finish(m1_usb_model_t *m, unsigned ch)
{
    usb_model_fifo_t *f = &m->fifo[ch];
    release(f);
    m1_usb_model_irq(m, ch, f->tag, f->pending_len, true, false);
}

void m1_usb_model_advance(m1_usb_model_t *m, uint32_t ms)
{
    m->now += ms;
    for (unsigned ch = 0; ch < CHANNELS; ++ch) {
        usb_model_fifo_t *f = &m->fifo[ch];
        if (!f->remaining) continue;
        if (f->remaining > ms) f->remaining -= ms;
        else finish(m, ch);
    }
}

static bool token(m1_usb_model_t *m, uint8_t ep, void *dst, const void *src,
                  uint16_t len, uint16_t *actual)
{
    if (!m->connected || m->unplugged || m->suspended || (m->bus & (UNPLUG | RESET)) ||
        (!(ep & 0x7f) && (m->bus & SETUP))) return false;
    for (unsigned ch = 0; ch < CHANNELS; ++ch) {
        usb_model_fifo_t *f = &m->fifo[ch];
        if (f->phase != USB_RUNNING || f->remaining || (f->route & STALL) ||
            f->in != ((ep & 0x80) != 0) || (ch ? (uint8_t)f->route != ep : (ep & 0x7f) != 0)) continue;
        uint16_t n = (uint16_t)(f->ps1 >> 8);
        if (f->in) {
            if (len < n || (n && !dst)) return false;
            if (n) memcpy(dst, f->dma, n);
            *actual = n;
        } else {
            if (len > n || (len && !src)) return false;
            if (len) memcpy(f->dma, src, len);
            n = len;
        }
        f->pending_len = n;
        f->remaining = m->delay_ms;
        if (!f->remaining) finish(m, ch);
        return true;
    }
    return false;
}

bool m1_usb_model_in(m1_usb_model_t *m, uint8_t ep, void *data,
                     uint16_t capacity, uint16_t *actual)
{
    return (ep & 0x80) && actual && token(m, ep, data, NULL, capacity, actual);
}

bool m1_usb_model_out(m1_usb_model_t *m, uint8_t ep, const void *data, uint16_t len)
{
    return !(ep & 0x80) && token(m, ep, NULL, data, len, NULL);
}
