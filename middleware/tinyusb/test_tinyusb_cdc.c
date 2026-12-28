#include "m1_cdc.h"
#include "m1_usb_model.h"
#include "tusb.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define CHECK(expr) do { if (!(expr)) { \
    fprintf(stderr, "%s:%d: %s\n", __func__, __LINE__, #expr); exit(1); \
} } while (0)

static m1_usb_model_t bus;
static uint8_t buffer[128];

static void pump(void)
{
    tusb_int_handler(0, true);
    CHECK(m1_cdc_poll());
    CHECK(!bus.faults);
}

static void setup(uint8_t type, uint8_t request, uint16_t value, uint16_t length)
{
    const uint8_t raw[8] = { type, request, (uint8_t)value, (uint8_t)(value >> 8),
                             0, 0, (uint8_t)length, (uint8_t)(length >> 8) };
    CHECK(m1_usb_model_setup(&bus, raw));
    pump();
}

static void in(uint8_t ep, uint8_t *dest, uint16_t expected)
{
    uint16_t n = UINT16_MAX;
    CHECK(m1_usb_model_in(&bus, ep, dest, expected, &n));
    CHECK(n == expected);
    pump();
}

static void out(uint8_t ep, const void *data, uint16_t len)
{
    CHECK(m1_usb_model_out(&bus, ep, data, len));
    pump();
}

static void enumerate(uint8_t address)
{
    CHECK(m1_usb_model_reset(&bus));
    pump();
    CHECK(!tud_mounted() && !m1_cdc_connected() && !bus.address);
    setup(0x80, 6, 0x0100, 8);
    in(0x80, buffer, 8);
    CHECK(buffer[0] == 18 && buffer[1] == 1 && buffer[7] == 64);
    out(0, NULL, 0);

    setup(0, 5, address, 0);
    CHECK(!bus.address);
    in(0x80, NULL, 0);
    CHECK(bus.address == address);
    setup(0x80, 6, 0x0100, 64);
    in(0x80, buffer, 18);
    CHECK(buffer[4] == 0xef && buffer[17] == 1);
    out(0, NULL, 0);

    /* Unknown descriptor must stall EP0. A fresh SETUP clears that halt. */
    setup(0x80, 6, 0x0301, 32);
    uint16_t n;
    CHECK(!m1_usb_model_in(&bus, 0x80, buffer, sizeof buffer, &n));
    setup(0x80, 6, 0x0200, 9);
    in(0x80, buffer, 9);
    CHECK(buffer[1] == 2 && buffer[2] == 75 && !buffer[3] && buffer[4] == 2);
    out(0, NULL, 0);
    setup(0x80, 6, 0x0200, 255);
    in(0x80, buffer, 64);
    in(0x80, buffer + 64, 11);
    out(0, NULL, 0);
    CHECK(buffer[22] == 2 && buffer[57] == 10);
    CHECK(buffer[47] == 0x81 && buffer[63] == 0x02 && buffer[70] == 0x82);

    setup(0, 9, 1, 0);
    in(0x80, NULL, 0);
    CHECK(tud_mounted() && !m1_cdc_connected());
    setup(0x80, 8, 0, 1);
    in(0x80, buffer, 1);
    CHECK(buffer[0] == 1);
    out(0, NULL, 0);
}

static void configure_line(void)
{
    const uint8_t coding[] = { 0x00, 0xe1, 0, 0, 0, 0, 8 }; /* 57600 8N1 */
    setup(0x21, 0x20, 0, 7);
    out(0, coding, sizeof coding);
    in(0x80, NULL, 0);
    setup(0xa1, 0x21, 0, 7);
    in(0x80, buffer, 7);
    CHECK(memcmp(buffer, coding, sizeof coding) == 0);
    out(0, NULL, 0);
    setup(0x21, 0x22, 3, 0);
    CHECK(!m1_cdc_connected());
    in(0x80, NULL, 0);
    CHECK(m1_cdc_connected() && tud_cdc_get_line_state() == 3);
}

static void exchange(void)
{
    uint8_t bytes[128];
    for (unsigned i = 0; i < sizeof bytes; ++i) bytes[i] = (uint8_t)(2 * i);
    out(2, bytes, 64);
    out(2, bytes + 64, 64);
    CHECK(!m1_usb_model_out(&bus, 2, bytes, 1));
    CHECK(m1_cdc_read(buffer, sizeof buffer) == 128);
    CHECK(!memcmp(bytes, buffer, 128));
    CHECK(m1_cdc_write(bytes, 128) == 128);
    memset(buffer, 0, sizeof buffer);
    in(0x82, buffer, 64);
    in(0x82, buffer + 64, 64);
    in(0x82, NULL, 0); /* end of exact-multiple write */
    CHECK(!memcmp(bytes, buffer, 128));
    out(2, bytes, 5);
    CHECK(m1_cdc_read(buffer, sizeof buffer) == 5 && !memcmp(bytes, buffer, 5));
    CHECK(m1_cdc_write(bytes, 5) == 5);
    in(0x82, buffer, 5);
    CHECK(!memcmp(bytes, buffer, 5));
}

int main(void)
{
    m1_usb_model_init(&bus);
    m1_usb_io_t io = m1_usb_model_io(&bus);
    io.exclusive = false;
    CHECK(!m1_cdc_start(&io, 100) && !bus.writes);
    io.exclusive = true;
    CHECK(m1_cdc_start(&io, 100) && !m1_cdc_start(&io, 100));
    CHECK(!m1_cdc_write("!", 1));
    enumerate(17);
    configure_line();
    CHECK(m1_usb_model_suspend(&bus, true));
    pump();
    CHECK(!m1_cdc_connected());
    CHECK(m1_usb_model_suspend(&bus, false));
    pump();
    m1_usb_model_advance(&bus, 101); /* rearm idle bulk OUT */
    CHECK(m1_cdc_poll());
    exchange();

    out(2, "old", 3);
    CHECK(m1_cdc_write("old", 3) == 3);
    CHECK(m1_usb_model_disconnect(&bus));
    pump();
    CHECK(!bus.address && !m1_cdc_connected() && !tud_mounted());
    CHECK(tud_connect() && bus.connected);
    enumerate(29);
    configure_line();
    CHECK(!m1_cdc_read(buffer, sizeof buffer));
    exchange();
    setup(0, 9, 0, 0);
    in(0x80, NULL, 0);
    CHECK(!tud_mounted() && !m1_cdc_connected());
    CHECK(m1_cdc_stop() && !bus.connected && !bus.faults);
    CHECK(m1_cdc_start(&io, 100));
    enumerate(42);
    configure_line();
    CHECK(m1_cdc_write("timeout", 7) == 7);
    m1_usb_model_advance(&bus, 101);
    CHECK(!m1_cdc_poll() && !m1_cdc_connected());
    CHECK(m1_cdc_stop() && !bus.connected && !bus.faults);
    CHECK(m1_cdc_start(&io, 100));
    enumerate(43);
    /* A blocked stop must keep ownership of the outstanding OUT slot. */
    for (unsigned i = 0; i < M1_USB_CHANNELS; ++i) bus.fifo[i].stop_blocked = true;
    CHECK(!m1_cdc_stop() && !m1_cdc_start(&io, 100));
    for (unsigned i = 0; i < M1_USB_CHANNELS; ++i) bus.fifo[i].stop_blocked = false;
    CHECK(m1_cdc_stop() && !bus.connected && !bus.faults);
    return 0;
}
