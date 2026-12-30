#pragma once
#include "bsp/m1_usb_hal.h"

/* Serialized poll-only TinyUSB device backend. The callback context must
 * remain valid through quiesce and deinit. Never reenter from an event.
 * Failed quiesce requires retaining clocks, ownership and the DMA slot. */
bool m1_fotg_bind(const bm_fotg210_hal_t *io);
bool dcd_m1_poll(void);
bool dcd_m1_quiesce(void);

/* Optional observation callback. Values below 256 are transition IDs. */
enum {
    M1_FOTG_SAMPLE = 0x100, /* BUS, CX, VDMA */
    M1_FOTG_SETUP,          /* setup low, high (little endian) */
    M1_FOTG_CONFIG,         /* DAR before, after */
    M1_FOTG_STATUS_CHECK,   /* DAR, blockers, transferred */
    M1_FOTG_PRE_CONNECT,    /* MAIN, PHY */
    M1_FOTG_POST_CONNECT,   /* MAIN, PHY */
    M1_FOTG_FAULT,          /* error, software count, addr|phase<<8|kind<<16|ep<<24 */
    M1_FOTG_FAULT_TIME,     /* total|done<<16, start, elapsed */
    M1_FOTG_FAULT_SETUP,    /* last setup low, high */
    M1_FOTG_FAULT_DMA       /* DMA length, elapsed */
};
