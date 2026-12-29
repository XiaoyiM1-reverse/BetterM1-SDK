#include "bsp/m1_timer_source.h"

static int valid_modulus(uint64_t modulus)
{
    return modulus >= 2u && modulus <= M1_TIMER_MODULUS32;
}

int m1_timer_delta(uint64_t modulus, uint32_t start, uint32_t now, uint32_t *ticks)
{
    if (!ticks || !valid_modulus(modulus)) return M1_TIMER_INVALID;
    if (start >= modulus || now >= modulus) return M1_TIMER_RANGE;
    *ticks = now >= start ? now - start : (uint32_t)(modulus - start + now);
    return M1_TIMER_OK;
}

/* Both factors in the remainder product are at most UINT32_MAX. */
static int scale(uint64_t value, uint32_t mul, uint32_t div, int ceil_result, uint64_t *out)
{
    uint64_t whole, fraction, tail;
    if (!out || !mul || !div) return M1_TIMER_INVALID;
    whole = value / div;
    fraction = (value % div) * mul;
    tail = fraction / div;
    if (ceil_result && fraction % div) ++tail;
    if (whole > (UINT64_MAX - tail) / mul) return M1_TIMER_OVERFLOW;
    *out = whole * mul + tail;
    return M1_TIMER_OK;
}

int m1_timer_us_to_ticks(uint64_t us, uint32_t hz, uint64_t *ticks)
{
    return scale(us, hz, 1000000u, 1, ticks);
}

int m1_timer_ms_to_ticks(uint64_t ms, uint32_t hz, uint64_t *ticks)
{
    return scale(ms, hz, 1000u, 1, ticks);
}

int m1_timer_ticks_to_us(uint64_t ticks, uint32_t hz, uint64_t *us)
{
    return scale(ticks, 1000000u, hz, 0, us);
}

int m1_timer_ticks_to_ms(uint64_t ticks, uint32_t hz, uint64_t *ms)
{
    return scale(ticks, 1000u, hz, 0, ms);
}

int m1_timer_poll(const struct m1_timer_source *source, struct m1_timer_accumulator *acc)
{
    struct m1_timer_sample sample;
    uint32_t delta;
    int rc;
    if (!acc || !source || !source->read || !valid_modulus(source->modulus) ||
        !source->max_step || source->max_step >= source->modulus || !source->stall_limit)
        return M1_TIMER_INVALID;
    rc = source->read(source->ctx, &sample);
    if (rc) return rc;
    if (sample.count >= source->modulus) return M1_TIMER_RANGE;
    if (acc->initialized) {
        if (sample.control != acc->last.control) return M1_TIMER_CONTROL;
        rc = m1_timer_delta(source->modulus, acc->last.count, sample.count, &delta);
        if (rc) return rc;
        if (delta > source->max_step) return M1_TIMER_JUMP;
        if (delta > UINT64_MAX - acc->ticks) return M1_TIMER_OVERFLOW;
        if (!delta) {
            if (acc->stagnant < source->stall_limit) ++acc->stagnant;
            return acc->stagnant >= source->stall_limit ? M1_TIMER_STALLED : M1_TIMER_OK;
        }
        acc->ticks += delta;
    }
    acc->last = sample;
    acc->initialized = 1;
    acc->stagnant = 0;
    return M1_TIMER_OK;
}

int m1_timer_source_wait(const struct m1_timer_source *source,
                         m1_timer_condition_fn condition, void *ctx,
                         uint64_t timeout_ticks, uint32_t budget, uint32_t *samples)
{
    struct m1_timer_accumulator acc = {0};
    uint32_t count = 0;
    int rc;
    if (samples) *samples = 0;
    if (!condition || !budget) return M1_TIMER_INVALID;
    rc = m1_timer_poll(source, &acc);
    if (rc) return rc;
    while (count < budget) {
        ++count;
        if (samples) *samples = count;
        if (condition(ctx)) return M1_TIMER_OK;
        rc = m1_timer_poll(source, &acc);
        if (rc) return rc;
        if (timeout_ticks && acc.ticks >= timeout_ticks) return M1_TIMER_TIMEOUT;
    }
    return M1_TIMER_BUDGET;
}
