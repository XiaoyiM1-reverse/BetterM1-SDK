#pragma once
#include "bsp/m1_usb_hal.h"

/* Single serialized owner; no resource acquisition by this API. */
typedef struct {
    bool (*owner)(void);
    bool (*attached)(void);
    void (*event)(unsigned);
} m1_usb_access_t;
typedef struct { uint32_t main, phy, status, busy; } m1_usb_sample_t;
typedef struct {
    uint32_t prepare, release, before, enabled, restored;
    uint32_t timer_ctrl, initial_count, fault;
    m1_usb_sample_t initial, final;
    uint32_t valid, pre_main, pre_phy, reset_main, reset_phy;
} m1_usb_physical_status_t;

const m1_usb_physical_status_t *m1_usb_physical_status(void);
bool m1_usb_physical_prepare(const m1_usb_access_t *access);
bool m1_usb_physical_clock_ok(void);
bool m1_usb_physical_release(void);
bool m1_usb_physical_hal(bm_fotg210_hal_t *out);
