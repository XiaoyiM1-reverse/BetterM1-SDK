#include "usb_echo.h"
#include "m1_cdc.h"

static uint8_t pending[512];
static uint32_t next, end;

void usb_echo_reset(void)
{
    next = end = 0;
}

void usb_echo_step(uint32_t *rx, uint32_t *tx)
{
    uint32_t received = 0, accepted = 0;
    if (m1_cdc_connected()) {
        if (next == end) {
            next = 0;
            received = end = m1_cdc_read(pending, sizeof pending);
        }
        if (next < end) {
            accepted = m1_cdc_write(pending + next, end - next);
            next += accepted;
        } else {
            /* Retry even when no new data arrives and IN was busy. */
            m1_cdc_flush();
        }
    }
    if (rx) *rx = received;
    if (tx) *tx = accepted;
}
