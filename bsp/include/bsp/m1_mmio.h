#ifndef BSP_M1_MMIO_H
#define BSP_M1_MMIO_H

#include <stdint.h>

/** @file m1_mmio.h
 *  Native 32-bit register access. Base and byte offset must be word aligned.
 *  Caller supplies a valid device mapping and all required ordering barriers.
 */
static inline uint32_t m1_mmio_read32(const volatile void *base, uint32_t offset)
{
    return *(const volatile uint32_t *)((uintptr_t)base + offset);
}

/** Single store. No implicit read, readback, or write-buffer drain. */
static inline void m1_mmio_write32(volatile void *base, uint32_t offset, uint32_t value)
{
    *(volatile uint32_t *)((uintptr_t)base + offset) = value;
}

#endif
