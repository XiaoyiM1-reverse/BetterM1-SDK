/* 3.2-f2 only; derive from irq_window and wdt_runtime guest probes. */
#include "module_abi.h"
#define SHARED 0x415e5000u
#define HEADER 7u
#define STRIDE 8u
#ifdef SINGLE_10S
#define STAGES 1u
#elif defined(MODEL_LONG) || defined(MODEL_SECONDS)
#define STAGES 7u
#else
#define STAGES 4u
#endif
#define WORDS (HEADER + STRIDE * STAGES)
_Static_assert(64 + WORDS <= 127, "reserved LCDFAT report words");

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
#define STALE_LIMIT 256u
#define YIELD_MAX 1200000u
#define DLY_TSK ((int (*)(uint32_t))0x1967ecu)
#define STATUS (m1_cpu_read_cpsr() & 255u)

enum fault {
    ENTRY_STATE = 1, CONTROL, MASK_STATE, START, SAMPLE, BUDGET,
    POLL_LIMIT, STALLED, RESTORE, YIELD_START, YIELD_RC, YIELD_END,
    YIELD_INTERVAL, YIELD_STATE
};
static const struct stage { uint32_t target, cap, polls; } stages[] = {
#define STAGE(us, cap, polls) {(us) * 12u, cap, polls},
#define SECOND STAGE
#ifdef SINGLE_10S
    STAGE(10000000, 120120000, 40000000)
#else
#include "stages.def"
#endif
#undef SECOND
#undef STAGE
};
_Static_assert(sizeof stages / sizeof stages[0] == STAGES, "stage count");
static volatile uint32_t report[WORDS] = {0x31535749u, LC_RUN_TAG, 0, 0, STAGES};
static volatile uint32_t entered;

/* Capture entry SP before the compiler can touch the stack. */
__asm__(".text\n.global probe\nprobe:\n mov r1, sp\n ldr r2, =0x415f4000\n"
        " cmp r1, r2\n mvnne r0, #0\n bxne lr\n b run_guest\n .ltorg\n");

static uint32_t delta(uint32_t start, uint32_t end)
{
    return end >= start ? end-start : PERIOD-start+end;
}

static uint32_t stage(const struct stage *s, uint32_t ctrl, volatile uint32_t *r)
{
    uint32_t before = STATUS, start = 0, end = 0, ticks = 0, loops = 0, stale = 0;
    uint32_t fail = 0;
    if (before != M1_CPU_MODE_SVC) { r[0] = before; return ENTRY_STATE; }

    m1_irq_state_t saved = m1_cpu_interrupt_save(M1_INTERRUPT_ALL);
    uint32_t during = STATUS;
    if (saved || during != (before | M1_INTERRUPT_ALL)) fail = MASK_STATE;
    else {
        start = end = CLOCK5;
        if (start >= PERIOD) fail = START;
        else if (CTRL != ctrl) fail = SAMPLE;
        else while (ticks < s->target && loops < s->polls) {
            uint32_t prev = end;
            end = CLOCK5;
            ++loops;
            if (end >= PERIOD || CTRL != ctrl) { fail = SAMPLE; break; }
            uint32_t advance = delta(prev, end);
            if (advance > PERIOD/2 || (s->target >= PERIOD && advance > 120000u)) { fail = BUDGET; break; }
            ticks += advance;
            if (ticks > s->cap) { fail = BUDGET; break; }
            stale = advance ? 0 : stale+1;
            if (stale == STALE_LIMIT) { fail = STALLED; break; }
        }
        if (!fail && ticks < s->target) fail = POLL_LIMIT;
    }
    /* No path from the masked block can return without this restore. */
    m1_cpu_interrupt_restore(saved);
    uint32_t after = STATUS;
    r[0] = before | (saved << 8) | (during << 16) | (after << 24);
    r[1] = start; r[2] = end; r[3] = ticks; r[4] = loops;
    if (after != before) return RESTORE;
    if (fail) return fail;

    uint32_t ys = CLOCK5;
    r[5] = ys;
    if (ys >= PERIOD || CTRL != ctrl) return YIELD_START;
    if (STATUS != before) return YIELD_STATE;
    int rc = DLY_TSK(1);
    uint32_t ystatus = STATUS;
    r[7] = (uint32_t)rc;
    if (ystatus != before) {
        /* Repair I/F if the unexpected change did not alter mode/state. */
        if ((ystatus & ~M1_CPU_CPSR_IF_MASK) == before)
            m1_cpu_interrupt_restore(saved);
        return YIELD_STATE;
    }
    uint32_t ye = CLOCK5;
    r[6] = ye;
    if (rc) return YIELD_RC;
    if (ye >= PERIOD || CTRL != ctrl) return YIELD_END;
    uint32_t gap = delta(ys, ye);
    if (!gap || gap > YIELD_MAX) return YIELD_INTERVAL;
    return 0;
}

int32_t run_guest(const struct yl_api *api, uintptr_t sp)
{
    if (sp != 0x415f4000u || STATUS != M1_CPU_MODE_SVC) return -1;
    if (api->version != YL_ABI || api->size != sizeof *api || entered++ ||
        (uintptr_t)report != SHARED || report[1] != LC_RUN_TAG) return -2;
    report[2] = sp;
    uint32_t ctrl = CTRL;
    report[3] = ctrl;
    if (ctrl != 0xb71b0010u && ctrl != 0xb71b0050u) {
        report[6] = CONTROL;
        return -4;
    }
    for (unsigned i = 0; i < STAGES; ++i) {
        uint32_t fault = stage(stages+i, ctrl, report+HEADER+i*STRIDE);
        if (fault) {
            report[6] = ((i+1u) << 8) | fault;
            return -4;
        }
        report[5] = i+1u;
    }
    return 0x454c4601;
}
#endif
