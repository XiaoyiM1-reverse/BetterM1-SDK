#ifndef CORE_M1_CPU_H
#define CORE_M1_CPU_H

#include <stdint.h>

/** @file ARM926EJ-S: CPSR control field and CP15 write buffer. */
#define M1_CPU_CPSR_MODE_MASK  0x1fu
#define M1_CPU_CPSR_T          0x20u
#define M1_CPU_CPSR_F          0x40u
#define M1_CPU_CPSR_I          0x80u
#define M1_CPU_CPSR_IF_MASK    (M1_CPU_CPSR_I | M1_CPU_CPSR_F)

#define M1_CPU_MODE_USR 0x10u
#define M1_CPU_MODE_FIQ 0x11u
#define M1_CPU_MODE_IRQ 0x12u
#define M1_CPU_MODE_SVC 0x13u
#define M1_CPU_MODE_ABT 0x17u
#define M1_CPU_MODE_UND 0x1bu
#define M1_CPU_MODE_SYS 0x1fu

/** Return M[4:0] unchanged, including reserved encodings. */
static inline uint32_t m1_cpu_mode(uint32_t cpsr)
{
    return cpsr & M1_CPU_CPSR_MODE_MASK;
}

/** Return the disable bits, not the enabled or pending sources. */
static inline uint32_t m1_cpu_irq_mask(uint32_t cpsr)
{
    return cpsr & M1_CPU_CPSR_IF_MASK;
}

#if defined(__GNUC__) && defined(__arm__) && defined(__ARM_ARCH_5TEJ__) && !defined(__thumb__)
#define M1_CPU_HAS_ARM_ACCESS 1

static inline uint32_t m1_cpu_read_cpsr(void)
{
    uint32_t status;
    __asm__ volatile ("mrs %0, cpsr" : "=r" (status) :: "memory");
    return status;
}

/** Privileged ARM state only. Mask IRQ and FIQ; save their previous masks. */
static inline uint32_t m1_cpu_irq_save(void)
{
    uint32_t status, masked;
    __asm__ volatile ("mrs %0, cpsr\n\t"
                      "orr %1, %0, %2\n\t"
                      "msr cpsr_c, %1"
                      : "=&r" (status), "=&r" (masked)
                      : "I" (M1_CPU_CPSR_IF_MASK) : "memory");
    return m1_cpu_irq_mask(status);
}

/** Restore only I/F; preserve current mode and instruction set. */
static inline void m1_cpu_irq_restore(uint32_t saved)
{
    uint32_t status;
    __asm__ volatile ("mrs %0, cpsr\n\t"
                      "bic %0, %0, %1\n\t"
                      "orr %0, %0, %2\n\t"
                      "msr cpsr_c, %0"
                      : "=&r" (status)
                      : "I" (M1_CPU_CPSR_IF_MASK), "r" (m1_cpu_irq_mask(saved))
                      : "memory");
}

/** CP15 c7: drain CPU write buffer. Does not clean D-cache or wait for DMA. */
static inline void m1_cpu_drain_write_buffer(void)
{
    __asm__ volatile ("mcr p15, 0, %0, c7, c10, 4" :: "r" (0u) : "memory");
}
#else
#define M1_CPU_HAS_ARM_ACCESS 0
#endif

#endif
