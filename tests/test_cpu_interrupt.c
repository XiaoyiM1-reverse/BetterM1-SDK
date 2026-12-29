#include "core/m1_cpu.h"

/* Individual ARM entry points let Unicorn inspect CPSR between operations. */
_Static_assert(M1_INTERRUPT_IRQ == 0x80 && M1_INTERRUPT_FIQ == 0x40 &&
               M1_INTERRUPT_ALL == 0xc0, "CPSR I/F layout");

m1_irq_state_t save_mask(m1_interrupt_mask_t mask)
{
    return m1_cpu_interrupt_save(mask);
}

void restore_mask(m1_irq_state_t saved)
{
    m1_cpu_interrupt_restore(saved);
}

uint32_t save_legacy(void)
{
    return m1_cpu_irq_save();
}

void restore_legacy(uint32_t saved)
{
    m1_cpu_irq_restore(saved);
}

uint32_t read_state(void)
{
    return m1_cpu_interrupt_state();
}

uint32_t irq_enabled(void)
{
    return m1_cpu_irq_enabled();
}

uint32_t fiq_enabled(void)
{
    return m1_cpu_fiq_enabled();
}
