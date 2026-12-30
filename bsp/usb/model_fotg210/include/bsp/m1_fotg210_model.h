#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "bsp/m1_usb_hal.h"

#define BM_FOTG210_WINDOW 0x340u
#define BM_FOTG210_CHANNELS 5u
#define BM_FOTG210_START 1u
#define BM_FOTG210_IN 2u
#define BM_FOTG210_DONE(ch) (1u << (ch))
#define BM_FOTG210_ERROR(ch) (1u << (16u + (ch)))
#define BM_FOTG210_BUS_STATUS 0x14cu
#define BM_FOTG210_FIFO_BYTES 512u

typedef struct {
    uint32_t ps1, ps2, result_tag, actual;
    uint32_t remaining_ms;
    bool active;
    unsigned starts;
} bm_fotg210_channel_t;

typedef struct {
    uint32_t regs[BM_FOTG210_WINDOW / 4u];
    bm_fotg210_channel_t channel[BM_FOTG210_CHANNELS];
    uint32_t now_ms;
    uint32_t delay_ms;
    uint32_t status;
    uint32_t writes, barriers, prepares, completes, invalidates, faults;
    void *slot;
    bool prepared, in, w1c, connected, start_stuck;
} bm_fotg210_model_t;

void bm_fotg210_model_init(bm_fotg210_model_t *m);
bm_fotg210_hal_t bm_fotg210_model_hal(bm_fotg210_model_t *m);
void bm_fotg210_model_advance(bm_fotg210_model_t *m, uint32_t ms);
bool bm_fotg210_model_irq(bm_fotg210_model_t *m, unsigned ch,
                          uint32_t tag, uint32_t actual, bool done, bool error);
bool bm_fotg210_model_reset(bm_fotg210_model_t *m);
bool bm_fotg210_model_disconnect(bm_fotg210_model_t *m);
