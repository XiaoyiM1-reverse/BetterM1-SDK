#include "echo.h"
#include "m1_usb_model.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define CHECK(x) do { if (!(x)) { fprintf(stderr, "line %d: %s\n", __LINE__, #x); exit(1); } } while (0)
static m1_usb_model_t bus;

static void poll_app(void) { CHECK(echo_poll() && !bus.faults); }
static void setup(uint8_t type, uint8_t req, uint8_t value, uint8_t hi, uint8_t len)
{
    const uint8_t data[8] = {type, req, value, hi, 0, 0, len, 0};
    CHECK(m1_usb_model_setup(&bus, data));
    poll_app();
}
static void in(uint8_t ep, void *buf, uint16_t size)
{
    uint16_t n;
    CHECK(m1_usb_model_in(&bus, ep, buf, size, &n) && n == size);
    poll_app();
}
static void out(uint8_t ep, const void *buf, uint16_t size)
{
    CHECK(m1_usb_model_out(&bus, ep, buf, size));
    poll_app();
}

int main(void)
{
    uint8_t config[75], dev[18], input[1025], output[1025];
    m1_usb_model_init(&bus);
    m1_usb_io_t io = m1_usb_model_io(&bus);
    CHECK(m1_cdc_start(&io, 1000));
    echo_reset();
    CHECK(m1_usb_model_reset(&bus));
    poll_app();
    setup(0x80, 6, 0, 1, 18);
    in(0x80, dev, 18);
    CHECK(dev[0] == 18 && dev[7] == 64);
    out(0, NULL, 0);
    setup(0, 5, 17, 0, 0);
    in(0x80, NULL, 0);
    CHECK(bus.address == 17);
    setup(0x80, 6, 0, 2, 75);
    in(0x80, config, 64);
    in(0x80, config + 64, 11);
    out(0, NULL, 0);
    CHECK(config[22] == 2 && config[57] == 10 && config[63] == 2 && config[70] == 0x82);
    setup(0, 9, 1, 0, 0);
    in(0x80, NULL, 0);
    CHECK(!m1_cdc_connected());
    setup(0x21, 0x22, 1, 0, 0);
    in(0x80, NULL, 0);
    CHECK(m1_cdc_connected());
    for (unsigned i = 0; i < sizeof input; ++i) input[i] = (uint8_t)(i * 43u);
    unsigned sent = 0, received = 0, blocked = 0;
    for (unsigned i = 0; i < 200 && received < sizeof input; ++i) {
        if (sent < sizeof input) {
            uint16_t size = (uint16_t)(sizeof input - sent > 64 ? 64 : sizeof input - sent);
            if (m1_usb_model_out(&bus, 2, input + sent, size)) sent += size;
            else ++blocked;
            poll_app();
        }
        if (i >= 12) {
            uint8_t packet[64];
            uint16_t n = 0;
            if (m1_usb_model_in(&bus, 0x82, packet, sizeof packet, &n)) {
                CHECK(n <= sizeof output - received);
                memcpy(output + received, packet, n);
                received += n;
                poll_app();
            }
        }
    }
    fprintf(stderr, "blocked=%u sent=%u received=%u\n", blocked, sent, received);
    CHECK(blocked && sent == sizeof input && received == sizeof input);
    CHECK(!memcmp(input, output, sizeof input));
    CHECK(m1_cdc_stop());
    return 0;
}
