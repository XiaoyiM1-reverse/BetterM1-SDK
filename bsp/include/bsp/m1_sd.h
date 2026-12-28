#ifndef BSP_M1_SD_H
#define BSP_M1_SD_H
#include "sd_poll.h"

/* Supplied by the startup owner, never inferred from idle SD registers. */
enum m1_sd_claim {
    M1_SD_EXCLUSIVE = 1, M1_SD_DMA_STOPPED = 2, M1_SD_IDENT_BUS = 4,
    M1_SD_DEVICE_MAPPING = 8
};
enum m1_sd_gate {
    M1_SD_PASS, M1_SD_UNCLAIMED, M1_SD_NO_CARD, M1_SD_BUSY, M1_SD_CLOCK,
    M1_SD_BUS, M1_SD_PENDING, M1_SD_SIGNALS, M1_SD_MASKED,
    M1_SD_DMA_WAIT, M1_SD_RESET_WAIT, M1_SD_RATE, M1_SD_BUDGET
};
/* Read-only preflight. A failed binding clears the output callbacks. */
enum m1_sd_gate m1_sd_bind(struct sd_io *io, unsigned claims);
/* Decode paired snapshots without MMIO. Zero means unknown or conflicting. */
uint32_t m1_sd_source_hz(uint32_t caps, uint32_t selector);
/* Caller must verify channel 1 mapping and source frequency independently. */
struct m1_sd_diag {
    uint32_t samples, dma, clock, expected_div, planned_hz;
};
enum m1_sd_gate m1_sd_prepare(struct sd_io *io, unsigned claims, uint32_t source_hz,
                              uint32_t budget, struct m1_sd_diag *diag);
#endif
