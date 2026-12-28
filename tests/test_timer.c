#include "bsp/m1_timer.h"
#define CHECK(x) do { if (!(x)) return __LINE__; } while (0)

struct fake_clock { uint32_t now, step; unsigned calls; };
static uint32_t tick(void *ctx)
{
    struct fake_clock *clock = ctx;
    uint32_t value = clock->now;
    clock->now += clock->step;
    ++clock->calls;
    return value;
}
static int after_three(void *ctx)
{
    unsigned *calls = ctx;
    return ++*calls >= 3u;
}
static int never(void *ctx) { (void)ctx; return 0; }

int main(void)
{
    struct fake_clock clock = { 0xfffffffeu, 2u, 0u };
    struct m1_timer timer;
    uint32_t samples;
    unsigned condition_calls = 0;
    CHECK(m1_timer_init(&timer, tick, &clock) == M1_TIMER_OK);
    CHECK(m1_timer_elapsed(0xfffffffeu, 0u) == 2u);
    CHECK(m1_timer_expired(0xfffffffeu, 1u, 3u));
    CHECK(!m1_timer_expired(0xfffffffeu, 0u, 3u));
    CHECK(m1_timer_wait(&timer, after_three, &condition_calls, 0u, 5u, &samples) == M1_TIMER_OK);
    CHECK(samples == 3u && condition_calls == 3u);
    clock.now = 0xfffffffeu; clock.step = 1u;
    CHECK(m1_timer_wait(&timer, never, 0, 3u, 20u, &samples) == M1_TIMER_TIMEOUT);
    CHECK(samples == 3u);
    CHECK(m1_timer_wait(&timer, never, 0, 0u, 4u, &samples) == M1_TIMER_BUDGET);
    CHECK(samples == 4u);
    CHECK(m1_timer_wait(&timer, never, 0, 1u, 0u, &samples) == M1_TIMER_INVALID);
    return 0;
}
