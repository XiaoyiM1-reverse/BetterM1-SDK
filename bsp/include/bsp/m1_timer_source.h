#ifndef BSP_M1_TIMER_SOURCE_H
#define BSP_M1_TIMER_SOURCE_H

#include "bsp/m1_timer.h"

#define M1_TIMER_MODULUS32 (UINT64_C(1) << 32)

/* Also returns M1_TIMER_OK, INVALID, TIMEOUT and BUDGET from m1_timer.h. */
enum m1_timer_source_error {
    M1_TIMER_RANGE = -4,
    M1_TIMER_OVERFLOW = -5,
    M1_TIMER_STALLED = -6,
    M1_TIMER_CONTROL = -7,
    M1_TIMER_JUMP = -8,
    M1_TIMER_IO = -9,
    M1_TIMER_UNKNOWN = -10
};

struct m1_timer_sample {
    uint32_t control, count;
};

/* Return M1_TIMER_OK and fill both fields, or return a timer error. */
typedef int (*m1_timer_sample_fn)(void *ctx, struct m1_timer_sample *out);

struct m1_timer_source {
    m1_timer_sample_fn read;
    void *ctx;
    uint64_t modulus;    /* [2, 2^32], increasing count in [0, modulus) */
    uint32_t max_step;   /* largest plausible delta, nonzero and < modulus */
    uint32_t stall_limit; /* consecutive zero deltas before STALLED, nonzero */
};

/* Zero-initialize before first use. Caller-owned, serialize access. */
struct m1_timer_accumulator {
    uint64_t ticks;
    struct m1_timer_sample last;
    uint32_t stagnant;
    int initialized;
};

/* Adjacent samples MUST be less than one period apart: no way to detect
 * missed whole periods. Scalar output arguments are unchanged on error. */
int m1_timer_delta(uint64_t modulus, uint32_t start, uint32_t now, uint32_t *ticks);

/* Round delays up, elapsed durations down. hz is supplied by the caller. */
int m1_timer_us_to_ticks(uint64_t us, uint32_t hz, uint64_t *ticks);
int m1_timer_ms_to_ticks(uint64_t ms, uint32_t hz, uint64_t *ticks);
int m1_timer_ticks_to_us(uint64_t ticks, uint32_t hz, uint64_t *us);
int m1_timer_ticks_to_ms(uint64_t ticks, uint32_t hz, uint64_t *ms);

/* Keep source configuration fixed. First poll sets the baseline; stop and
 * reinitialize after any error. Invalid steps never advance ticks or last. */
int m1_timer_poll(const struct m1_timer_source *source, struct m1_timer_accumulator *acc);

/* One baseline read, then at most budget condition calls and budget more
 * reads. Condition wins before sampling. Zero timeout disables time limit.
 * Optional samples counts condition calls. Callbacks must themselves return
 * promptly. Not for ISRs; no watchdog or clock configuration is performed. */
int m1_timer_source_wait(const struct m1_timer_source *source,
                         m1_timer_condition_fn condition, void *ctx,
                         uint64_t timeout_ticks, uint32_t budget, uint32_t *samples);

#endif
