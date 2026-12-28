#include "m1_usb_model.h"
#include <stdio.h>
#include <string.h>

#define CHECK(x) do { if (!(x)) { fprintf(stderr, "%s:%d: %s\n", __func__, __LINE__, #x); return false; } } while (0)

static m1_usb_model_t m;
static m1_usb_t d;
static m1_usb_event_t last;
static unsigned count;
static bool isr;

static void notify(void *ctx, const m1_usb_event_t *event, bool in_isr)
{
    ++*(unsigned *)ctx;
    last = *event;
    isr = in_isr;
}

static bool begin(void)
{
    m1_usb_model_init(&m);
    m1_usb_io_t io = m1_usb_model_io(&m);
    CHECK(m1_usb_init(&d, &io, 10, notify, &count));
    CHECK(m1_usb_connect(&d, true));
    m1_usb_irq_enable(&d, true);
    count = 0;
    return true;
}

static bool end(void)
{
    CHECK(m1_usb_deinit(&d));
    CHECK(!m.connected && !m.faults);
    for (unsigned i = 0; i < 5; ++i) CHECK(m.fifo[i].phase == USB_IDLE);
    return true;
}

static bool registers(void)
{
    m1_usb_model_init(&m);
    m.clear = USB_MODEL_UNKNOWN;
    m1_usb_io_t io = m1_usb_model_io(&m);
    CHECK(!m1_usb_init(&d, &io, 10, notify, &count) && !m.writes);
    m.status = m.bus = 7;
    io.write(&m, 0x328, 1);
    CHECK(m.status == 7 && m.faults == 1);
    m.clear = USB_MODEL_W0C;
    io = m1_usb_model_io(&m);
    CHECK(!m1_usb_init(&d, &io, 10, notify, &count) && m.writes == 1);
    io.write(&m, 0x328, ~2u);
    io.write(&m, 0x400, ~4u);
    CHECK(m.status == 5 && m.bus == 3);
    m.clear = USB_MODEL_W1C;
    io = m1_usb_model_io(&m);
    io.write(&m, 0x328, 4);
    io.write(&m, 0x400, 1);
    CHECK(m.status == 1 && m.bus == 2);
    io.exclusive = false;
    CHECK(!m1_usb_init(&d, &io, 10, notify, &count) && m.writes == 5);
    io.write(&m, 0x410, 1);
    io.write(&m, 0x300, 1); /* no map, cache preparation, address or tag */
    io.write(&m, 0x1c0, 1); /* legacy single DMA */
    CHECK(!m.fifo[0].starts && m.faults == 3);
    return true;
}

static bool control(void)
{
    uint8_t address[] = {0, 5, 37, 0, 0, 0, 0, 0};
    uint8_t config[] = {0, 9, 1, 0, 0, 0, 0, 0};
    uint16_t n = 9;
    CHECK(begin());
    CHECK(m1_usb_model_setup(&m, address));
    m1_usb_irq(&d);
    CHECK(count == 1 && last.type == M1_USB_SETUP && !memcmp(last.setup, address, 8));
    CHECK(m1_usb_set_address(&d, 37));
    CHECK(m1_usb_model_in(&m, 0x80, NULL, 0, &n) && !n && !m.address);
    CHECK(m1_usb_model_setup(&m, config)); /* SETUP outranks pending status */
    m1_usb_irq(&d);
    CHECK(count == 2 && last.type == M1_USB_SETUP && !memcmp(last.setup, config, 8));
    CHECK(!m.address && !m.status);
    CHECK(m1_usb_stall(&d, 0, true) && !m1_usb_set_address(&d, 37));
    CHECK(m1_usb_model_setup(&m, address));
    m1_usb_irq(&d);
    CHECK(m1_usb_set_address(&d, 37));
    CHECK(m1_usb_model_in(&m, 0x80, NULL, 0, &n) && !m.address);
    m1_usb_irq(&d);
    CHECK(m.address == 37 && count == 4 && last.type == M1_USB_XFER && !last.actual);
    CHECK(m1_usb_model_reset(&m));
    m1_usb_irq(&d);
    CHECK(!m.address && count == 5 && last.type == M1_USB_RESET);
    return end();
}

static bool packets(void)
{
    uint8_t src[128], rx[128], dst[128];
    uint16_t n;
    for (unsigned i = 0; i < sizeof src; ++i) src[i] = (uint8_t)(i + 1);
    memset(rx, 0, sizeof rx);
    CHECK(begin());
    CHECK(m1_usb_open(&d, 8, M1_USB_BULK, 64));
    CHECK(m1_usb_open(&d, 0x88, M1_USB_BULK, 64));
    CHECK(m1_usb_open(&d, 0x81, M1_USB_INTERRUPT, 16));
    CHECK(m1_usb_open(&d, 4, M1_USB_BULK, 32));
    CHECK(m1_usb_xfer(&d, 8, rx, sizeof rx));
    CHECK(m1_usb_xfer(&d, 0x88, src, sizeof src));
    unsigned writes = m.writes;
    CHECK(!m1_usb_open(&d, 0x89, M1_USB_BULK, 64));
    CHECK(!m1_usb_open(&d, 0x82, M1_USB_BULK, 64));
    CHECK(!m1_usb_open(&d, 0x88, M1_USB_BULK, 64));
    CHECK(!m1_usb_set_address(&d, 128));
    CHECK(!m1_usb_xfer(&d, 8, rx, 1));
    CHECK(!m1_usb_xfer(&d, 4, NULL, 1));
    CHECK(!m1_usb_xfer(&d, 0x98, rx, 1));
    CHECK(m.writes == writes && m.prepares == 2);
    CHECK(!m1_usb_model_out(&m, 8, src, 65));
    CHECK(!m1_usb_model_in(&m, 0x88, dst, 63, &n));
    CHECK(m1_usb_model_out(&m, 8, src, 64));
    CHECK(m1_usb_model_in(&m, 0x88, dst, 64, &n) && n == 64);
    CHECK(!rx[0] && !m.invalidates && m.status == 6);
    m1_usb_irq(&d);
    CHECK(!count && !memcmp(rx, src, 64) && m.invalidates == 1 && m.prepares == 4);
    CHECK(m1_usb_model_out(&m, 8, src + 64, 3));
    m1_usb_irq(&d);
    CHECK(count == 1 && last.actual == 67 && last.ep == 8 && last.result == M1_USB_OK);
    CHECK(!memcmp(rx, src, 67) && !rx[67] && m.invalidates == 2);
    CHECK(m1_usb_model_in(&m, 0x88, dst + 64, 64, &n) && n == 64);
    m1_usb_irq(&d);
    CHECK(count == 2 && last.actual == 128 && !memcmp(src, dst, 128));
    CHECK(!m1_usb_model_in(&m, 0x88, dst, 64, &n));
    CHECK(m1_usb_xfer(&d, 8, rx, 64) && m1_usb_model_out(&m, 8, NULL, 0));
    m1_usb_irq(&d);
    CHECK(count == 3 && !last.actual && last.result == M1_USB_OK);
    CHECK(m1_usb_close(&d, 4));
    writes = m.writes;
    CHECK(!m1_usb_open(&d, 4, M1_USB_BULK, 65));
    CHECK(!m1_usb_open(&d, 4, M1_USB_BULK, 15));
    CHECK(!m1_usb_open(&d, 4, M1_USB_CONTROL, 64) && m.writes == writes);
    return end();
}

static bool interrupts(void)
{
    uint8_t rx = 0, byte = 73;
    CHECK(begin());
    CHECK(m1_usb_open(&d, 2, M1_USB_BULK, 64));
    usb_model_fifo_t *f = &m.fifo[1];
    f->map_blocked = true;
    unsigned writes = m.writes;
    CHECK(!m1_usb_xfer(&d, 2, &rx, 1) && m.writes == writes);
    f->map_blocked = false;
    m.delay_ms = 4;
    CHECK(m1_usb_xfer(&d, 2, &rx, 1));
    uint32_t tag = f->tag;
    CHECK(m1_usb_model_out(&m, 2, &byte, 1));
    CHECK(!m1_usb_model_out(&m, 2, &byte, 1));
    m1_usb_model_advance(&m, 3);
    CHECK(!m.status);
    m1_usb_irq_enable(&d, false);
    m1_usb_model_advance(&m, 1);
    m1_usb_irq(&d);
    CHECK(!count && m.status == 2 && !rx);
    m.status |= 0x80000000u;
    m1_usb_poll(&d);
    CHECK(count == 1 && !isr && rx == byte && m.status == 0x80000000u);
    m1_usb_irq_enable(&d, true);
    CHECK(m1_usb_model_irq(&m, 1, tag, 1, true, false));
    m1_usb_irq(&d);
    CHECK(count == 1);
    CHECK(m1_usb_xfer(&d, 2, &rx, 1) && f->tag != tag);
    CHECK(m1_usb_model_irq(&m, 1, tag, 1, true, true));
    m1_usb_irq(&d);
    CHECK(count == 1 && !f->stops);
    CHECK(m1_usb_model_irq(&m, 1, f->tag, 1, true, false));
    m1_usb_irq(&d);
    CHECK(count == 1 && m.invalidates == 1 && f->phase == USB_RUNNING);
    CHECK(m1_usb_model_irq(&m, 1, f->tag, 1, true, true));
    m1_usb_irq(&d);
    CHECK(count == 2 && isr && last.result == M1_USB_ERROR && !last.actual && f->stops == 1);
    CHECK(m1_usb_xfer(&d, 2, &rx, 1));
    CHECK(m1_usb_model_irq(&m, 1, f->tag, 2, true, false));
    m1_usb_irq(&d);
    CHECK(count == 3 && last.result == M1_USB_ERROR && rx == byte);
    unsigned toggles = f->toggles;
    CHECK(m1_usb_stall(&d, 2, true) && (f->route & 0x100));
    CHECK(!m1_usb_xfer(&d, 2, &rx, 1));
    CHECK(m1_usb_stall(&d, 2, false) && f->toggles == toggles + 1);
    CHECK(m1_usb_xfer(&d, 2, &rx, 1));
    return end();
}

static bool lifetime(void)
{
    uint8_t rx = 0, byte = 41;
    CHECK(begin());
    CHECK(m1_usb_open(&d, 7, M1_USB_BULK, 8));
    usb_model_fifo_t *f = &m.fifo[1];
    m.now = UINT32_MAX - 5;
    m.delay_ms = 20;
    CHECK(m1_usb_xfer(&d, 7, &rx, 1) && m1_usb_model_out(&m, 7, &byte, 1));
    m1_usb_model_advance(&m, 9);
    m1_usb_poll(&d);
    CHECK(!count && !f->stops);
    f->stop_blocked = true;
    m1_usb_model_advance(&m, 1);
    m1_usb_poll(&d);
    CHECK(!count && f->stops == 1 && !m.invalidates);
    CHECK(!m1_usb_xfer(&d, 7, &rx, 1));
    f->stop_blocked = false;
    m1_usb_poll(&d);
    CHECK(count == 1 && last.result == M1_USB_TIMEOUT && !isr && !rx);
    m1_usb_model_advance(&m, 20);
    CHECK(!m.status && m.invalidates == 1);
    CHECK(m1_usb_xfer(&d, 7, &rx, 1) && m1_usb_model_out(&m, 7, &byte, 1));
    f->stop_blocked = true;
    CHECK(!m1_usb_cancel(&d, 7));
    m1_usb_model_advance(&m, 20);
    m1_usb_irq(&d);
    CHECK(count == 1 && !rx && !m1_usb_xfer(&d, 7, &rx, 1));
    f->stop_blocked = false;
    CHECK(m1_usb_cancel(&d, 7) && m.invalidates == 2);
    CHECK(m1_usb_xfer(&d, 7, &rx, 1));
    f->stop_blocked = true;
    CHECK(m1_usb_model_reset(&m));
    m1_usb_irq(&d);
    CHECK(count == 1 && m.bus && !m1_usb_xfer(&d, 7, &rx, 1));
    f->stop_blocked = false;
    m1_usb_irq(&d);
    CHECK(count == 2 && last.type == M1_USB_RESET && !m.bus && !f->route);
    CHECK(m1_usb_model_suspend(&m, true));
    m1_usb_irq(&d);
    CHECK(last.type == M1_USB_SUSPEND && !m1_usb_set_address(&d, 3));
    CHECK(m1_usb_model_suspend(&m, false));
    m1_usb_irq(&d);
    CHECK(last.type == M1_USB_RESUME && m1_usb_open(&d, 7, M1_USB_BULK, 8));
    m.delay_ms = 0;
    CHECK(m1_usb_xfer(&d, 7, &rx, 1) && m1_usb_model_out(&m, 7, &byte, 1));
    CHECK(m1_usb_model_disconnect(&m));
    m1_usb_irq(&d);
    CHECK(count == 5 && last.type == M1_USB_UNPLUG && !rx && !m.connected && !m.status);
    CHECK(!m1_usb_xfer(&d, 7, &rx, 1));
    CHECK(m1_usb_connect(&d, true) && m1_usb_model_reset(&m));
    m1_usb_irq(&d);
    CHECK(count == 6 && last.type == M1_USB_RESET);
    return end();
}

static bool paused(void)
{
    uint8_t src[9] = {1,2,3,4,5,6,7,8,9}, rx[9] = {0};
    uint16_t n;
    CHECK(begin());
    CHECK(m1_usb_open(&d, 0x83, M1_USB_BULK, 8));
    CHECK(m1_usb_open(&d, 3, M1_USB_BULK, 8));
    CHECK(m1_usb_xfer(&d, 0x83, src, 9));
    CHECK(m1_usb_xfer(&d, 3, rx, 9));
    m1_usb_model_advance(&m, 6);
    CHECK(m1_usb_model_out(&m, 3, src, 8));
    CHECK(m1_usb_model_suspend(&m, true));
    m1_usb_irq(&d);
    CHECK(count == 1 && last.type == M1_USB_SUSPEND && m.fifo[2].starts == 1);
    CHECK(!m1_usb_model_in(&m, 0x83, rx, sizeof rx, &n));
    m1_usb_model_advance(&m, 1000);
    m1_usb_poll(&d);
    CHECK(count == 1 && !m.fifo[1].stops && !m.fifo[2].stops);
    CHECK(m1_usb_model_suspend(&m, false));
    m1_usb_irq(&d);
    CHECK(count == 2 && last.type == M1_USB_RESUME && m.fifo[2].starts == 2);
    CHECK(m1_usb_model_out(&m, 3, src + 8, 1));
    m1_usb_irq(&d);
    CHECK(count == 3 && last.actual == 9 && !memcmp(src, rx, 9));
    m1_usb_model_advance(&m, 3);
    m1_usb_poll(&d);
    CHECK(count == 3);
    m1_usb_model_advance(&m, 1);
    m1_usb_poll(&d);
    CHECK(count == 4 && last.ep == 0x83 && last.result == M1_USB_TIMEOUT);
    CHECK(m1_usb_xfer(&d, 0x83, src, 9));
    CHECK(m1_usb_model_irq(&m, 1, m.fifo[1].tag, 7, true, false));
    m1_usb_irq(&d);
    CHECK(count == 5 && last.result == M1_USB_ERROR && !last.actual);
    return end();
}

/* Inject a bad address after the model has acquired the CPU slot. */
static uint32_t bad_bus;
static bool bad_map(void *ctx, uint8_t ch, uint8_t *slot, uint32_t *bus)
{
    if (!m1_usb_model_io(ctx).map(ctx, ch, slot, bus)) return false;
    *bus = bad_bus;
    return true;
}

static bool rejected_mapping(void)
{
    uint8_t data[9] = {0};
    CHECK(begin());
    CHECK(m1_usb_open(&d, 2, M1_USB_BULK, 8));
    usb_model_fifo_t *f = &m.fifo[1];
    d.io.map = bad_map;
    unsigned writes = m.writes;
    bad_bus = 0x10001;
    CHECK(!m1_usb_xfer(&d, 2, data, 9));
    CHECK(f->stops == 1 && f->phase == USB_IDLE && !count);
    bad_bus = UINT32_MAX - 31u; /* aligned, but the 64-byte slot wraps */
    f->stop_blocked = true;
    CHECK(!m1_usb_xfer(&d, 2, data, 9));
    CHECK(f->stops == 2 && f->phase == USB_MAPPED);
    CHECK(!m1_usb_xfer(&d, 2, data, 9) && !m1_usb_close(&d, 2));
    f->stop_blocked = false;
    CHECK(m1_usb_cancel(&d, 2) && f->phase == USB_IDLE);
    CHECK(!count && !m.prepares && !m.invalidates && !f->starts && m.writes == writes);

    /* A failed continuation owns a previously accepted request. */
    d.io.map = m1_usb_model_io(&m).map;
    CHECK(m1_usb_xfer(&d, 2, data, 9) && m1_usb_model_out(&m, 2, data, 8));
    d.io.map = bad_map;
    f->stop_blocked = true;
    m1_usb_irq(&d);
    CHECK(!count && f->phase == USB_MAPPED && !m1_usb_xfer(&d, 2, data, 1));
    f->stop_blocked = false;
    m1_usb_poll(&d);
    CHECK(count == 1 && last.result == M1_USB_ERROR && last.actual == 8);
    CHECK(f->phase == USB_IDLE && m.prepares == 1 && m.invalidates == 1 && f->starts == 1);
    d.io.map = m1_usb_model_io(&m).map;
    CHECK(m1_usb_xfer(&d, 2, data, 1));
    return end();
}

int main(void)
{
    return registers() && control() && packets() && interrupts() && lifetime() && paused() &&
           rejected_mapping() ? 0 : 1;
}
