#ifndef BSP_M1_TIMER_H
#define BSP_M1_TIMER_H

/* M1 Timer interface. No register address is assumed by this interface. */
#include <stdint.h>

typedef uint32_t (*m1_timer_counter_fn)(void *ctx);
typedef int (*m1_timer_condition_fn)(void *ctx);

struct m1_timer {
    m1_timer_counter_fn counter;
    void *ctx;
};

enum m1_timer_result {
    M1_TIMER_OK = 0,
    M1_TIMER_INVALID = -1,
    M1_TIMER_TIMEOUT = -2,
    M1_TIMER_BUDGET = -3
};

/* Bind a 32-bit free-running counter source. The source must increment modulo 2^32. */
int m1_timer_init(struct m1_timer *timer, m1_timer_counter_fn counter, void *ctx);

/* Read the counter. Returns zero for an unbound timer. */
uint32_t m1_timer_now(const struct m1_timer *timer);

/* Return modulo-2^32 elapsed ticks; valid intervals are less than 2^32 ticks. */
uint32_t m1_timer_elapsed(uint32_t start, uint32_t now);

/* Test a timeout using unsigned subtraction; works across one counter wrap. */
int m1_timer_expired(uint32_t start, uint32_t now, uint32_t timeout_ticks);

/*
 * Poll condition until it succeeds, timeout_ticks elapse, or budget samples are
 * consumed. A zero timeout disables the time limit; a zero budget is invalid.
 */
enum m1_timer_result m1_timer_wait(const struct m1_timer *timer,
                                   m1_timer_condition_fn condition,
                                   void *condition_ctx,
                                   uint32_t timeout_ticks,
                                   uint32_t budget,
                                   uint32_t *samples);

#endif
