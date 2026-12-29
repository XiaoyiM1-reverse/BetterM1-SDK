#include "m1_watchdog_model.h"

#include <stdio.h>

#define CHECK(x) do { \
    if (!(x)) { \
        fprintf(stderr, "%s:%d: %s\n", __func__, __LINE__, #x); \
        return false; \
    } \
} while (0)

static bool service_rounds(void)
{
    m1_watchdog_model_t m;
    const uint32_t irq = M1_WATCHDOG_MODEL_IRQ;
    const uint32_t task = M1_WATCHDOG_MODEL_TASK;
    const uint32_t external = M1_WATCHDOG_MODEL_EXTERNAL;
    CHECK(!m1_watchdog_model_init(NULL, 8, M1_WATCHDOG_MODEL_ALL, 0));
    CHECK(m1_watchdog_model_init(&m, 8, M1_WATCHDOG_MODEL_ALL, 0));
    CHECK(!m1_watchdog_model_init(&m, 0, M1_WATCHDOG_MODEL_ALL, 3));
    CHECK(!m1_watchdog_model_init(&m, 9, UINT32_MAX, 3));
    CHECK(m.remaining_ticks == 8 && m.required_mask == M1_WATCHDOG_MODEL_ALL);
    CHECK(m.observation_tick == 0 && m.watchdog_tick == 0 && m.generation == 0);
    CHECK(m1_watchdog_model_heartbeat(&m, 0, 0) == M1_WATCHDOG_MODEL_INVALID);
    CHECK(m1_watchdog_model_heartbeat(&m, irq | task, 0) == M1_WATCHDOG_MODEL_INVALID);
    CHECK(m1_watchdog_model_heartbeat(&m, irq, 1) == M1_WATCHDOG_MODEL_WRONG_GENERATION);
    CHECK(m.seen_mask == 0);

    m1_watchdog_model_advance(&m, 7);
    CHECK(m1_watchdog_model_heartbeat(&m, irq, 0) == M1_WATCHDOG_MODEL_OK);
    CHECK(m1_watchdog_model_heartbeat(&m, irq, 0) == M1_WATCHDOG_MODEL_DUPLICATE_HEARTBEAT);
    CHECK(m1_watchdog_model_service(&m, 0) == M1_WATCHDOG_MODEL_MISSING_HEARTBEAT);
    CHECK(m1_watchdog_model_heartbeat(&m, task, 0) == M1_WATCHDOG_MODEL_OK);
    CHECK(m1_watchdog_model_service(&m, 0) == M1_WATCHDOG_MODEL_MISSING_HEARTBEAT);
    CHECK(m1_watchdog_model_heartbeat(&m, external, 0) == M1_WATCHDOG_MODEL_OK);
    CHECK(m.remaining_ticks == 1 && m.watchdog_tick == 7 && m.observation_tick == 7);
    CHECK(m1_watchdog_model_service(&m, 0) == M1_WATCHDOG_MODEL_OK);
    CHECK(m.generation == 1 && m.seen_mask == 0 && m.remaining_ticks == 8);
    m1_watchdog_model_advance(&m, 1);
    CHECK(m1_watchdog_model_service(&m, 0) == M1_WATCHDOG_MODEL_WRONG_GENERATION);
    CHECK(m1_watchdog_model_service(&m, 2) == M1_WATCHDOG_MODEL_WRONG_GENERATION);
    CHECK(m1_watchdog_model_heartbeat(&m, irq, 0) == M1_WATCHDOG_MODEL_WRONG_GENERATION);
    CHECK(m1_watchdog_model_service(&m, 1) == M1_WATCHDOG_MODEL_MISSING_HEARTBEAT);
    CHECK(m.remaining_ticks == 7 && m.seen_mask == 0 && m.generation == 1);
    CHECK(m1_watchdog_model_heartbeat(&m, irq, 1) == M1_WATCHDOG_MODEL_OK);
    CHECK(m1_watchdog_model_heartbeat(&m, task, 1) == M1_WATCHDOG_MODEL_OK);
    CHECK(m1_watchdog_model_heartbeat(&m, external, 1) == M1_WATCHDOG_MODEL_OK);

    m1_watchdog_model_advance(&m, 7);
    CHECK(m.expired && m.remaining_ticks == 0);
    CHECK(m.expiry_watchdog_tick == 15 && m.expiry_observation_tick == 15);
    CHECK(m1_watchdog_model_service(&m, 1) == M1_WATCHDOG_MODEL_EXPIRED);
    m1_watchdog_model_advance(&m, 1);
    CHECK(m1_watchdog_model_service(&m, 1) == M1_WATCHDOG_MODEL_EXPIRED);
    CHECK(m1_watchdog_model_heartbeat(&m, irq, 1) == M1_WATCHDOG_MODEL_EXPIRED);
    CHECK(m.generation == 1 && m.seen_mask == M1_WATCHDOG_MODEL_ALL);
    CHECK(m.expiry_watchdog_tick == 15 && m.expiry_observation_tick == 15);
    return true;
}

static bool clocks_and_missing_sources(void)
{
    for (uint32_t missing = M1_WATCHDOG_MODEL_IRQ;
         missing <= M1_WATCHDOG_MODEL_EXTERNAL; missing <<= 1) {
        m1_watchdog_model_t m;
        CHECK(m1_watchdog_model_init(&m, 5, M1_WATCHDOG_MODEL_ALL, UINT32_MAX - 2u));
        m1_watchdog_model_advance(&m, 2);
        m1_watchdog_model_set_clock_running(&m, false);
        m1_watchdog_model_advance(&m, 9);
        for (uint32_t source = M1_WATCHDOG_MODEL_IRQ;
             source <= M1_WATCHDOG_MODEL_EXTERNAL; source <<= 1) {
            if (source != missing)
                CHECK(m1_watchdog_model_heartbeat(&m, source, 0) == M1_WATCHDOG_MODEL_OK);
        }
        CHECK(m1_watchdog_model_service(&m, 0) == M1_WATCHDOG_MODEL_CLOCK_STOPPED);
        CHECK(m.watchdog_tick == UINT32_MAX && m.observation_tick == 8);
        CHECK(!m.expired && m.remaining_ticks == 3 && m.generation == 0);
        m1_watchdog_model_set_clock_running(&m, true);
        CHECK(m1_watchdog_model_service(&m, 0) == M1_WATCHDOG_MODEL_MISSING_HEARTBEAT);
        m1_watchdog_model_advance(&m, 2);
        CHECK(!m.expired && m.remaining_ticks == 1);
        m1_watchdog_model_advance(&m, 1);
        CHECK(m.expired && m.expiry_watchdog_tick == 2 && m.expiry_observation_tick == 11);
    }

    /* All evidence can arrive while stopped, but only a running clock can
     * be serviced. A stopped service preserves both evidence and time. */
    m1_watchdog_model_t stopped;
    CHECK(m1_watchdog_model_init(&stopped, 3, M1_WATCHDOG_MODEL_EXTERNAL, 0));
    m1_watchdog_model_advance(&stopped, 2);
    m1_watchdog_model_set_clock_running(&stopped, false);
    CHECK(m1_watchdog_model_heartbeat(&stopped, M1_WATCHDOG_MODEL_EXTERNAL, 0) ==
          M1_WATCHDOG_MODEL_OK);
    CHECK(m1_watchdog_model_service(&stopped, 0) == M1_WATCHDOG_MODEL_CLOCK_STOPPED);
    CHECK(stopped.remaining_ticks == 1 && stopped.generation == 0);
    CHECK(stopped.seen_mask == M1_WATCHDOG_MODEL_EXTERNAL);
    m1_watchdog_model_set_clock_running(&stopped, true);
    CHECK(m1_watchdog_model_service(&stopped, 0) == M1_WATCHDOG_MODEL_OK);
    CHECK(stopped.remaining_ticks == 3 && stopped.generation == 1 && stopped.seen_mask == 0);

    /* Empty policy is a timing-only control, not a hardware default. */
    m1_watchdog_model_t m;
    CHECK(m1_watchdog_model_init(&m, 1, 0, 0));
    m1_watchdog_model_set_clock_running(&m, false);
    m1_watchdog_model_advance(&m, UINT64_MAX);
    CHECK(!m.expired && m.remaining_ticks == 1);
    m1_watchdog_model_set_clock_running(&m, true);
    CHECK(m1_watchdog_model_service(&m, 0) == M1_WATCHDOG_MODEL_OK);
    m1_watchdog_model_advance(&m, 0);
    CHECK(!m.expired && m.remaining_ticks == 1);
    m1_watchdog_model_advance(&m, 1);
    CHECK(m.expired && m.expiry_watchdog_tick == 1 && m.expiry_observation_tick == 0);
    return true;
}

/* Independent, deliberately slow oracle: counts up one watchdog tick per
 * step and compares against the configured timeout, with no batch math. */
static bool compare_tick_by_tick(void)
{
    for (uint32_t seed = 0; seed < 64; ++seed) {
        m1_watchdog_model_t m;
        const uint32_t timeout = (seed % 13u) + 1u;
        uint32_t observed = UINT32_MAX - seed;
        uint32_t watchdog = observed;
        uint32_t spent = 0;
        uint32_t expiry_observed = 0;
        uint32_t expiry_watchdog = 0;

        CHECK(m1_watchdog_model_init(&m, timeout, 0, observed));
        for (uint32_t step = 0; step < 16; ++step) {
            const bool running = ((seed + step) % 4u) != 0;
            const uint32_t ticks = (seed + step * 3u) % 7u;
            m1_watchdog_model_set_clock_running(&m, running);
            m1_watchdog_model_advance(&m, ticks);
            for (uint32_t i = 0; i < ticks; ++i) {
                ++observed;
                if (running) {
                    ++watchdog;
                    if (spent < timeout && ++spent == timeout) {
                        expiry_observed = observed;
                        expiry_watchdog = watchdog;
                    }
                }
            }

            CHECK(m.expired == (spent == timeout));
            CHECK(m.watchdog_tick == watchdog && m.observation_tick == observed);
            CHECK(m.remaining_ticks == timeout - spent);
            CHECK(m.expiry_observation_tick == expiry_observed);
            CHECK(m.expiry_watchdog_tick == expiry_watchdog);

            if (step % 3u == 0) {
                const m1_watchdog_model_result_t expected = spent == timeout ?
                    M1_WATCHDOG_MODEL_EXPIRED : running ? M1_WATCHDOG_MODEL_OK :
                    M1_WATCHDOG_MODEL_CLOCK_STOPPED;
                CHECK(m1_watchdog_model_service(&m, m.generation) == expected);
                if (expected == M1_WATCHDOG_MODEL_OK)
                    spent = 0;
                CHECK(m.remaining_ticks == timeout - spent);
            }
        }
    }
    return true;
}

static bool maximum_timeout_and_multiple_wraps(void)
{
    m1_watchdog_model_t m;
    CHECK(m1_watchdog_model_init(&m, UINT32_MAX, 0, 2));
    m1_watchdog_model_advance(&m, (uint64_t)UINT32_MAX - 1u);
    CHECK(!m.expired && m.remaining_ticks == 1 && m.watchdog_tick == 0);
    m1_watchdog_model_advance(&m, 1);
    CHECK(m.expired && m.expiry_watchdog_tick == 1 && m.expiry_observation_tick == 1);

    CHECK(m1_watchdog_model_init(&m, UINT32_MAX, 0, 2));
    m1_watchdog_model_advance(&m, (UINT64_C(3) << 32) + 7u);
    CHECK(m.expired && m.remaining_ticks == 0 && m.watchdog_tick == 9);
    CHECK(m.expiry_watchdog_tick == 1 && m.expiry_observation_tick == 1);
    return true;
}

int main(void)
{
    return service_rounds() && clocks_and_missing_sources() && compare_tick_by_tick() &&
        maximum_timeout_and_multiple_wraps() ? 0 : 1;
}
