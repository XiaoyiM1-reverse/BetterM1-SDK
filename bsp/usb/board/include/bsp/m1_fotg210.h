#ifndef M1_FOTG210_H
#define M1_FOTG210_H
#include <stdint.h>

/* Relative offsets only. No MMIO, mapping or ownership implied. */
enum {
    M1_FOTG_DAR = 0x104, M1_FOTG_AFTER_CONFIG = 0x80,
    M1_FOTG_CX = 0x120, M1_FOTG_CX_STATUS = 0x144,
    M1_FOTG_FIFO_STATUS = 0x148, M1_FOTG_FIFO_COUNT = 0x1b0,
    M1_FOTG_VDMA_CX = 0x300, M1_FOTG_VDMA_FIFO0 = 0x308,
    M1_FOTG_VDMA_STATUS = 0x328, M1_FOTG_VDMA_MASK = 0x32c,
    M1_FOTG_VDMA_ENABLE = 0x330
};

static inline uint32_t m1_fotg_dar_config(uint32_t dar, int enabled)
{
    return enabled ? dar | M1_FOTG_AFTER_CONFIG : dar & ~(uint32_t)M1_FOTG_AFTER_CONFIG;
}

/* Channel 0 = control, 1..4 = FIFO0..3. Not a USB endpoint address. */
static inline uint32_t m1_fotg_vdma_offset(unsigned channel)
{
    return channel <= 4 ? M1_FOTG_VDMA_CX + 8u * channel : UINT32_MAX;
}
#endif
