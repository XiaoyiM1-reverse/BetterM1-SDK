#include "core/m1_cpu.h"

int main(void)
{
    /* B618: retained SVC sample, neither interrupt class masked. */
    if (m1_cpu_mode(0x60000013u) != M1_CPU_MODE_SVC ||
        m1_cpu_irq_mask(0x60000013u) != 0u) return 1;
    if (m1_cpu_irq_mask(0x92u) != M1_CPU_CPSR_I ||
        m1_cpu_irq_mask(0x51u) != M1_CPU_CPSR_F) return 2;
    for (uint32_t low = 0; low < 256u; ++low) {
        uint32_t cpsr = 0xffffff00u | low;
        if (m1_cpu_mode(cpsr) != low % 32u) return 3;
        if (m1_cpu_irq_mask(cpsr) != (low / 64u) * 64u) return 4;
    }
    return 0;
}
