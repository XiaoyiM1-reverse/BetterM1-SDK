#include "betterm1/log.h"
#include "betterm1/usb_log.h"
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

static void pump(void)
{
    tusb_int_handler(0, true);
    CHECK(m1_cdc_poll() && !bus.faults);
}

static void control(uint8_t type, uint8_t request, uint8_t value)
{
    const uint8_t setup[] = { type, request, value, 0, 0, 0, 0, 0 };
    uint16_t n = UINT16_MAX;
    CHECK(m1_usb_model_setup(&bus, setup));
    pump();
    CHECK(m1_usb_model_in(&bus, 0x80, NULL, 0, &n) && !n);
    pump();
}

static void connect_host(uint8_t address)
{
    CHECK(m1_usb_model_reset(&bus));
    pump();
    control(0, 5, address);
    control(0, 9, 1);
    CHECK(bus.address == address && tud_mounted() && !m1_cdc_connected());
    CHECK(!betterm1_usb_log_drain(SIZE_MAX));
    control(0x21, 0x22, 1); /* SET_CONTROL_LINE_STATE: DTR */
    CHECK(m1_cdc_connected());
}

/* Compare at the simulated host, including data already in flight. */
static void receive(const uint8_t *expected, size_t size)
{
    uint8_t packet[M1_USB_MPS];
    uint16_t n;
    while (size) {
        CHECK(m1_usb_model_in(&bus, 0x82, packet, sizeof packet, &n));
        CHECK(n && n <= size && !memcmp(packet, expected, n));
        expected += n;
        size -= n;
        pump();
    }
    if (m1_usb_model_in(&bus, 0x82, packet, sizeof packet, &n)) {
        CHECK(!n); /* optional terminating ZLP */
        pump();
        CHECK(!m1_usb_model_in(&bus, 0x82, packet, sizeof packet, &n));
    }
}

static void backpressure(void)
{
    /* Hold the first short packet on EP2 IN. Fill all but one FIFO slot. */
    enum { FIFO = CFG_TUD_CDC_TX_BUFSIZE, ROOM = BETTERM1_LOG_CAPACITY - 1u };
    static uint8_t bytes[FIFO + 1u + ROOM + 1u];
    for (size_t i = 0; i < sizeof bytes; ++i) bytes[i] = (uint8_t)(i * 37u);
    for (size_t i = 0; i < FIFO; ++i) {
        CHECK(betterm1_log_write(bytes + i, 1) == 1);
        CHECK(betterm1_usb_log_drain(1) == 1);
    }
    /* Position the tail at zero to offer one contiguous span even for tiny rings. */
    betterm1_log_init(NULL, NULL);
    CHECK(betterm1_log_write(bytes + FIFO, ROOM) == ROOM);
    CHECK(!betterm1_usb_log_drain(0));
    CHECK(betterm1_usb_log_drain(SIZE_MAX) == 1);
    CHECK(!betterm1_log_write("xx", 2) && betterm1_log_dropped() == 1);
    CHECK(betterm1_log_write(bytes + FIFO + ROOM, 1) == 1);
    CHECK(!betterm1_log_write("x", 1) && betterm1_log_dropped() == 2);
    for (unsigned i = 0; i < 8; ++i) CHECK(!betterm1_usb_log_drain(SIZE_MAX));
    CHECK(betterm1_log_dropped() == 2);
    receive(bytes, FIFO + 1u);

    size_t pos = FIFO + 1u;
    CHECK(betterm1_usb_log_drain(1) == 1);
    receive(bytes + pos, 1);
    ++pos;
    /* Queue one more byte at index zero, after the pending tail. */
    CHECK(betterm1_log_write(bytes + sizeof bytes - 1, 1) == 1);
    while (pos < sizeof bytes) {
        const size_t accepted = betterm1_usb_log_drain(17);
        CHECK(accepted && accepted <= 17 && accepted <= sizeof bytes - pos);
        receive(bytes + pos, accepted);
        pos += accepted;
    }
    CHECK(!betterm1_usb_log_drain(1) && betterm1_log_dropped() == 2);
}

int main(void)
{
    m1_usb_model_init(&bus);
    m1_usb_io_t io = m1_usb_model_io(&bus);
    betterm1_log_init(NULL, NULL);
    CHECK(betterm1_log_write("A", 1) == 1 && !betterm1_usb_log_drain(1));
    CHECK(m1_cdc_start(&io, 100));
    connect_host(7);
    CHECK(betterm1_usb_log_drain(1) == 1);
    receive((const uint8_t *)"A", 1);
    backpressure();

    /* 'B' is accepted but never read. Only 'C' still belongs to Log. */
    CHECK(betterm1_log_write("B", 1) == 1 && betterm1_usb_log_drain(1) == 1);
    CHECK(betterm1_log_write("C", 1) == 1);
    CHECK(m1_usb_model_disconnect(&bus));
    pump();
    CHECK(!m1_cdc_connected() && !betterm1_usb_log_drain(1));
    CHECK(tud_connect());
    connect_host(9);
    CHECK(betterm1_usb_log_drain(1) == 1);
    receive((const uint8_t *)"C", 1);
    CHECK(!betterm1_usb_log_drain(1) && betterm1_log_dropped() == 2);
    CHECK(m1_cdc_stop() && !bus.faults && !bus.connected);
    return 0;
}
