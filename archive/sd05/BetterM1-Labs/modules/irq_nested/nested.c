/* CORE05 Lab3: one hosted f2 guest, a bounded sequence of I/F windows. */
#include "module_abi.h"

#define SHARED 0x415e5000u
#define ROWS 12u
#define WORDS (3u + 5u * ROWS)
_Static_assert(64u + WORDS == 127u, "leave the final checksum word intact");

#ifdef HOST_REPORT
extern int __real_d_fat_run(uint32_t *);
int __wrap_d_fat_run(uint32_t *r)
{
    int rc = __real_d_fat_run(r);
    if (r[33]) {
        const volatile uint32_t *src = (const volatile uint32_t *)SHARED;
        for (unsigned i = 0; i < WORDS; ++i) r[64 + i] = src[i];
    }
    return rc;
}
#else
#include "core/m1_cpu.h"

#define READ(a) (*(volatile const uint32_t *)(a))
#define CTRL READ(0x22810050u)
#define CLOCK5 READ(0x22810054u)
#define PERIOD 12000000u
#define INNER_BEGIN 300u
#define INNER_END 900u
#define TARGET 1200u
#define LIMIT 4096u
#define I M1_INTERRUPT_IRQ
#define F M1_INTERRUPT_FIQ
#define A M1_INTERRUPT_ALL

enum fault {
    OK, BEFORE, OUTER_SAVE, START, SAMPLE, JUMP, STOPPED, INNER_BUDGET,
    INNER_SAVE, INNER_RESTORE, OUTER_RESTORE, FINAL_CTRL
};

static volatile uint32_t report[WORDS] = {0x314e4649u, LC_RUN_TAG}; /* IFN1 */
static uint32_t entered;
static const uint8_t profiles[ROWS][2] = {
    {0, 0}, {I, 0}, {F, 0}, {A, 0}, {I, A}, {F, A},
    {I, I}, {F, F}, {A, I}, {A, F}, {I, F}, {F, I},
};

__asm__(".text\n.global probe\nprobe:\n mov r1, sp\n ldr r2, =0x415f4000\n"
        " cmp r1, r2\n mvnne r0, #0\n bxne lr\n b run_guest\n .ltorg\n");

static uint32_t cpsr_control(void)
{
    return m1_cpu_read_cpsr() & 255u;
}

struct clock_window { uint32_t start, end, ticks, loops, ctrl; };

/* All stages share the same origin, timer control and iteration budget. */
static enum fault advance(struct clock_window *w, uint32_t until)
{
    while (w->ticks < until && w->loops < LIMIT) {
        ++w->loops;
        w->end = CLOCK5;
        if (w->end >= PERIOD || CTRL != w->ctrl) return SAMPLE;
        uint32_t ticks = w->end >= w->start ? w->end - w->start : PERIOD - w->start + w->end;
        if (ticks > PERIOD / 2 || ticks < w->ticks) return JUMP;
        w->ticks = ticks;
    }
    return w->ticks < until ? STOPPED : OK;
}

/* Stable offline observer point; not a guest ABI entry. */
static __attribute__((noinline, noclone)) enum fault run_case(unsigned n, uint32_t ctrl)
{
    const uint32_t outer = profiles[n][0], inner = profiles[n][1];
    uint32_t before = cpsr_control(), in_outer = 0, in_inner = 0, mid = 0, after;
    m1_irq_state_t save_outer = 0, save_inner = 0;
    struct clock_window w = {0, 0, 0, 0, ctrl};
    enum fault fault = OK;
    uint32_t cleanup = 0;

    if (before != M1_CPU_MODE_SVC || CTRL != ctrl) { fault = BEFORE; goto record; }
    if (outer) save_outer = m1_cpu_interrupt_save((m1_interrupt_mask_t)outer);
    in_outer = cpsr_control();
    if (save_outer != m1_cpu_irq_mask(before) || in_outer != (before | outer)) {
        fault = OUTER_SAVE;
        goto restore_outer;
    }

    w.start = w.end = CLOCK5;
    if (w.start >= PERIOD) { fault = START; goto restore_outer; }
    if (!inner) {
        fault = advance(&w, TARGET);
        goto restore_outer;
    }

    fault = advance(&w, INNER_BEGIN);
    if (fault) goto restore_outer;
    if (w.ticks >= INNER_END) { fault = INNER_BUDGET; goto restore_outer; }

    save_inner = m1_cpu_interrupt_save((m1_interrupt_mask_t)inner);
    in_inner = cpsr_control();
    if (save_inner != m1_cpu_irq_mask(in_outer) || in_inner != (in_outer | inner)) {
        fault = INNER_SAVE;
    } else {
        fault = advance(&w, INNER_END);
        if (!fault && w.ticks >= TARGET) fault = INNER_BUDGET;
    }
    /* In an error path, trust the independently verified pre-save I/F if
       the SDK returned a bad token. Never restore the outer layer first. */
    m1_irq_state_t expected = m1_cpu_irq_mask(in_outer);
    m1_cpu_interrupt_restore(save_inner == expected ? save_inner : expected);
    mid = cpsr_control();
    if (mid != in_outer) {
        cleanup |= 1u;
        if (!fault) fault = INNER_RESTORE;
    }
    if (!fault) fault = advance(&w, TARGET);

restore_outer:
    if (outer) {
        m1_irq_state_t original = m1_cpu_irq_mask(before);
        m1_cpu_interrupt_restore(save_outer == original ? save_outer : original);
    }
record:
    after = cpsr_control();
    if (after != before) {
        cleanup |= 2u;
        if (!fault) fault = OUTER_RESTORE;
        /* Best effort when still in the same ARM mode: record the failed
           transition above; do not continue even if this retry succeeds. */
        if (outer && (after & ~M1_CPU_CPSR_IF_MASK) == M1_CPU_MODE_SVC)
            m1_cpu_interrupt_restore(m1_cpu_irq_mask(before));
    }
    if (CTRL != ctrl && !fault) fault = FINAL_CTRL;
    volatile uint32_t *row = report + 3u + 5u * n;
    row[0] = before | (in_outer << 8) | (in_inner << 16) | (mid << 24);
    row[1] = after | ((save_outer & 255u) << 8) | ((save_inner & 255u) << 16) |
             ((uint32_t)fault << 24);
    row[2] = w.start;
    row[3] = w.end;
    row[4] = w.loops | (cleanup << 16);
    return fault;
}

int32_t run_guest(const struct yl_api *api, uintptr_t sp)
{
    if (sp != 0x415f4000u || cpsr_control() != M1_CPU_MODE_SVC) return -1;
    if (api->version != YL_ABI || api->size != sizeof *api || entered++ ||
        (uintptr_t)report != SHARED || report[1] != LC_RUN_TAG) return -2;
    const uint32_t ctrl = CTRL;
    report[2] = ctrl;
    if (ctrl != 0xb71b0010u && ctrl != 0xb71b0050u) return -3;
    for (unsigned n = 0; n < ROWS; ++n) {
        if (run_case(n, ctrl)) return -4;
    }
    return 0x454c4601;
}
#endif
