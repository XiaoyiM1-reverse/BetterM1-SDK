/* Debugger-visible RAM checkpoints. No peripheral or OEM service required. */
#include "core/m1_cpu.h"
#include "bsp/m1_timer.h"

volatile uint32_t entry_cpsr;
volatile uint32_t heartbeat;

int main(void)
{
    entry_cpsr = m1_cpu_read_cpsr();
    uint32_t start = 0xfffffff0u;
    uint32_t tick = start;
    for (;;) {
        /* Synthetic ticks exercise wraparound, not wall-clock timing. */
        if (m1_timer_expired(start, ++tick, 32u)) {
            ++heartbeat;
            start = tick;
        }
    }
}
