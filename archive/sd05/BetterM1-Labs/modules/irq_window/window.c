/* CORE05 Lab3, hosted f2. Shared report at the start of guest RW. */
#include "module_abi.h"
#define SHARED 0x415e5000u
#define WORDS 15
#ifdef HOST_REPORT
extern int __real_d_fat_run(uint32_t *);
int __wrap_d_fat_run(uint32_t *r)
{
    int rc = __real_d_fat_run(r);
    if (r[33]) {
        const volatile uint32_t *src = (const volatile uint32_t *)SHARED;
        for (unsigned i = 0; i < WORDS; ++i) r[64+i] = src[i];
    }
    return rc;
}
#else
#include "core/m1_cpu.h"
#define READ(a) (*(volatile const uint32_t *)(a))
#define CTRL READ(0x22810050u)
#define CLOCK5 READ(0x22810054u)
#define PERIOD 12000000u
#define TARGET 1200u
#define LIMIT 4096u
#ifndef WINDOW_MASK
#define WINDOW_MASK 0
#endif
static volatile uint32_t report[WORDS] = {0x33574649u, LC_RUN_TAG, WINDOW_MASK, TARGET};
static volatile uint32_t entered;
__asm__(".text\n.global probe\nprobe:\n mov r1, sp\n ldr r2, =0x415f4000\n"
        " cmp r1, r2\n mvnne r0, #0\n bxne lr\n b run_guest\n .ltorg\n");

int32_t run_guest(const struct yl_api *api, uintptr_t sp)
{
    uint32_t before = m1_cpu_read_cpsr() & 255u;
    if (sp != 0x415f4000u || before != M1_CPU_MODE_SVC) return -1;
    if (api->version != YL_ABI || api->size != sizeof *api || entered++ ||
        (uintptr_t)report != SHARED || report[1] != LC_RUN_TAG) return -2;
    uint32_t ctrl = CTRL;
    if (ctrl != 0xb71b0010u && ctrl != 0xb71b0050u) return -3;
    uint32_t ticks = 0, loops = 0, fault = 0;
    /* Compile baseline without any MSR. All window exits converge here. */
#ifdef MASKED
    m1_irq_state_t saved = m1_cpu_interrupt_save(WINDOW_MASK);
#else
    m1_irq_state_t saved = m1_cpu_interrupt_state();
#endif
    uint32_t during = m1_cpu_read_cpsr() & 255u;
    uint32_t start = CLOCK5, now = start;
    if (saved || during != (before | WINDOW_MASK)) fault = 1;
    else if (start >= PERIOD) fault = 2;
    else {
        do {
            ++loops;
            now = CLOCK5;
            if (now >= PERIOD || CTRL != ctrl) { fault = 3; break; }
            ticks = now >= start ? now-start : PERIOD-start+now;
            if (ticks > PERIOD/2) { fault = 4; break; }
        } while (ticks < TARGET && loops < LIMIT);
        if (!fault && ticks < TARGET) fault = 5;
    }
#ifdef MASKED
    m1_cpu_interrupt_restore(saved);
#endif
    uint32_t after = m1_cpu_read_cpsr() & 255u;
    if (after != before) fault = 6;
    report[4] = sp; report[5] = before; report[6] = saved;
    report[7] = during; report[8] = after; report[9] = ctrl;
    report[10] = start; report[11] = now; report[12] = ticks;
    report[13] = loops; report[14] = fault;
    return fault ? -4 : 0x454c4601;
}
#endif
