#ifndef BSP_M1_DMA_H
#define BSP_M1_DMA_H

#include <stdint.h>
#include "bsp/m1_mmio.h"

/* Explicit channel windows; channel 4 is not contiguous. */
#define M1_DMA0_BASE 0x300a8000u
#define M1_DMA1_BASE 0x300a9000u
#define M1_DMA2_BASE 0x300aa000u
#define M1_DMA3_BASE 0x300ab000u
#define M1_DMA4_BASE 0x300ae000u
/* DMA1, SD FIFO to RAM. */
#define M1_DMA1_FIFO_ADDR 0x00u
#define M1_DMA1_MEM_ADDR 0x04u
#define M1_DMA1_LENGTH 0x08u
#define M1_DMA1_CONFIG 0x20u
#define M1_DMA1_CONTROL 0xfcu
#define M1_DMA1_RELEASE_BIT 2u
/* Read for availability; writes submit, never restore from a snapshot. */
#define M1_DMA_STATUS 0x0cu
#define M1_DMA_AVAILABLE 1u

/** DMA1_STAT read-side predicate only; does not grant channel ownership. */
static inline int m1_dma1_available(uint32_t status)
{
    return status != UINT32_MAX && (status & M1_DMA_AVAILABLE) != 0u;
}

/** Read DMA1_STAT once from a mapped channel window. Never submits a command. */
static inline uint32_t m1_dma1_read_status(const volatile void *base)
{
    return m1_mmio_read32(base, M1_DMA_STATUS);
}
/* Port B routing observed in 3.2-cn. Not a channel reservation. */
#define M1_SD_DMA_CHANNEL 1u
#if M1_SD_DMA_CHANNEL == 1u
#define M1_SD_DMA_BASE M1_DMA1_BASE
#else
#error Unverified SD DMA channel mapping
#endif

#endif
