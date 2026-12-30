#include "instance.h"
#include "m1_usb_model.h"
#include <stdio.h>
#include <stdlib.h>

#define CHECK(e) do { if (!(e)) { fprintf(stderr, "%d: %s\n", __LINE__, #e); exit(1); } } while (0)
const instance_t *monitor(void);
const instance_t *logger(void);
static m1_usb_model_t bus;
static const instance_t *owner;

static bool idle(void)
{
    for (unsigned i = 0; i < M1_USB_CHANNELS; ++i)
        if (bus.fifo[i].phase != USB_IDLE) return false;
    return true;
}

/* Lab arbiter: neither copy of the SDK can see the other's static state. */
static bool acquire(const instance_t *next)
{
    if (owner || bus.connected || !idle()) return false;
    m1_usb_io_t io = m1_usb_model_io(&bus);
    owner = next; /* retain ownership even on partial initialization */
    return owner->start(&io, 100);
}

static bool release_owner(void)
{
    if (!owner || !owner->stop() || bus.connected || !idle() || bus.faults) return false;
    owner = NULL;
    return true;
}

static void control(uint8_t type, uint8_t request, uint8_t value)
{
    const uint8_t raw[] = {type, request, value, 0, 0, 0, 0, 0};
    uint16_t n;
    CHECK(m1_usb_model_setup(&bus, raw) && owner->poll());
    CHECK(m1_usb_model_in(&bus, 0x80, NULL, 0, &n) && !n && owner->poll());
}

static void session(const instance_t *next, uint8_t id)
{
    CHECK(acquire(next) && bus.connected && !owner->connected());
    CHECK(m1_usb_model_reset(&bus) && owner->poll());
    control(0, 5, id);
    CHECK(bus.address == id);
    control(0, 9, 1);
    CHECK(!owner->connected());
    control(0x21, 0x22, 3);
    CHECK(owner->connected());
    uint8_t byte = 0;
    uint16_t n;
    CHECK(!owner->read(&byte, 1));
    CHECK(!m1_usb_model_in(&bus, 0x82, &byte, 1, &n));
    CHECK(m1_usb_model_out(&bus, 2, &id, 1) && owner->poll());
    CHECK(owner->read(&byte, 1) == 1 && byte == id);
    CHECK(owner->write(&id, 1) == 1);
    byte = 0;
    CHECK(m1_usb_model_in(&bus, 0x82, &byte, 1, &n) && n == 1 && byte == id);
    CHECK(owner->poll() && !bus.faults);
    /* Leave unread RX and unacknowledged TX for shutdown. */
    CHECK(m1_usb_model_out(&bus, 2, "x", 1) && owner->poll());
    CHECK(owner->write("y", 1) == 1 && !idle());
}

int main(void)
{
    m1_usb_model_init(&bus);
    CHECK(monitor()->start != logger()->start);
    session(monitor(), 1);
    for (uint8_t i = 1; i <= 10; ++i) {
        CHECK(!acquire(logger()) && release_owner());
        session(logger(), (uint8_t)(2*i));
        CHECK(!monitor()->connected() && release_owner());
        session(monitor(), (uint8_t)(2*i+1));
        CHECK(!logger()->connected());
    }
    for (unsigned i = 0; i < M1_USB_CHANNELS; ++i) bus.fifo[i].stop_blocked = true;
    CHECK(!release_owner() && owner == monitor() && !idle());
    unsigned writes = bus.writes;
    CHECK(!acquire(logger()) && bus.writes == writes && !owner->connected());
    for (unsigned i = 0; i < M1_USB_CHANNELS; ++i) bus.fifo[i].stop_blocked = false;
    CHECK(release_owner());
    session(logger(), 22);
    m1_usb_model_advance(&bus, 101);
    CHECK(!owner->poll() && !owner->connected() && !acquire(monitor()));
    CHECK(release_owner());
    session(monitor(), 23);
    CHECK(release_owner());
    printf("roundtrips=10 blocked_stop=isolated tx_timeout=isolated prepares=%u invalidates=%u faults=%u\n",
           bus.prepares, bus.invalidates, bus.faults);
    return 0;
}
