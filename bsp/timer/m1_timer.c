#include "bsp/m1_timer.h"

int m1_timer_init(struct m1_timer *timer, m1_timer_counter_fn counter, void *ctx)
{
    if (!timer || !counter) return M1_TIMER_INVALID;
    timer->counter = counter;
    timer->ctx = ctx;
    return M1_TIMER_OK;
}

uint32_t m1_timer_now(const struct m1_timer *timer)
{
    return (timer && timer->counter) ? timer->counter(timer->ctx) : 0u;
}

uint32_t m1_timer_elapsed(uint32_t start, uint32_t now)
{
    return now - start;
}

int m1_timer_expired(uint32_t start, uint32_t now, uint32_t timeout_ticks)
{
    return m1_timer_elapsed(start, now) >= timeout_ticks;
}

enum m1_timer_result m1_timer_wait(const struct m1_timer *timer,
                                   m1_timer_condition_fn condition,
                                   void *condition_ctx,
                                   uint32_t timeout_ticks,
                                   uint32_t budget,
                                   uint32_t *samples)
{
    uint32_t begin, count = 0;
    if (samples) *samples = 0u;
    if (!timer || !timer->counter || !condition || !budget)
        return M1_TIMER_INVALID;
    begin = m1_timer_now(timer);
    while (count < budget) {
        ++count;
        if (condition(condition_ctx)) {
            if (samples) *samples = count;
            return M1_TIMER_OK;
        }
        if (timeout_ticks && m1_timer_expired(begin, m1_timer_now(timer), timeout_ticks)) {
            if (samples) *samples = count;
            return M1_TIMER_TIMEOUT;
        }
    }
    if (samples) *samples = count;
    return M1_TIMER_BUDGET;
}
