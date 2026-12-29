#include "m1_watchdog_model.h"

bool m1_watchdog_model_init(m1_watchdog_model_t *model, uint32_t timeout_ticks,
                            uint32_t required_mask, uint32_t initial_tick)
{
    if (!model || timeout_ticks == 0 ||
        (required_mask & ~(uint32_t)M1_WATCHDOG_MODEL_ALL) != 0)
        return false;

    *model = (m1_watchdog_model_t){
        .observation_tick = initial_tick,
        .watchdog_tick = initial_tick,
        .timeout_ticks = timeout_ticks,
        .remaining_ticks = timeout_ticks,
        .required_mask = required_mask,
        .clock_running = true,
    };
    return true;
}

void m1_watchdog_model_set_clock_running(m1_watchdog_model_t *model, bool running)
{
    model->clock_running = running;
}

void m1_watchdog_model_advance(m1_watchdog_model_t *model, uint64_t elapsed_ticks)
{
    if (model->clock_running) {
        if (!model->expired) {
            if (elapsed_ticks >= model->remaining_ticks) {
                model->expiry_observation_tick = model->observation_tick + model->remaining_ticks;
                model->expiry_watchdog_tick = model->watchdog_tick + model->remaining_ticks;
                model->remaining_ticks = 0;
                model->expired = true;
            } else {
                model->remaining_ticks -= (uint32_t)elapsed_ticks;
            }
        }
        model->watchdog_tick += (uint32_t)elapsed_ticks;
    }
    model->observation_tick += (uint32_t)elapsed_ticks;
}

m1_watchdog_model_result_t m1_watchdog_model_heartbeat(m1_watchdog_model_t *model,
                                                       uint32_t source,
                                                       uint64_t generation)
{
    if (source != M1_WATCHDOG_MODEL_IRQ && source != M1_WATCHDOG_MODEL_TASK &&
        source != M1_WATCHDOG_MODEL_EXTERNAL)
        return M1_WATCHDOG_MODEL_INVALID;
    if (model->expired)
        return M1_WATCHDOG_MODEL_EXPIRED;
    if (generation != model->generation)
        return M1_WATCHDOG_MODEL_WRONG_GENERATION;
    if ((model->seen_mask & source) != 0)
        return M1_WATCHDOG_MODEL_DUPLICATE_HEARTBEAT;

    model->seen_mask |= source;
    return M1_WATCHDOG_MODEL_OK;
}

m1_watchdog_model_result_t m1_watchdog_model_service(m1_watchdog_model_t *model,
                                                     uint64_t generation)
{
    if (model->expired)
        return M1_WATCHDOG_MODEL_EXPIRED;
    if (generation != model->generation)
        return M1_WATCHDOG_MODEL_WRONG_GENERATION;
    if (!model->clock_running)
        return M1_WATCHDOG_MODEL_CLOCK_STOPPED;
    if ((model->seen_mask & model->required_mask) != model->required_mask)
        return M1_WATCHDOG_MODEL_MISSING_HEARTBEAT;

    model->remaining_ticks = model->timeout_ticks;
    model->seen_mask = 0;
    ++model->generation;
    return M1_WATCHDOG_MODEL_OK;
}
