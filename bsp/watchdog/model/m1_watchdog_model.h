#ifndef M1_WATCHDOG_MODEL_H
#define M1_WATCHDOG_MODEL_H

#include <stdbool.h>
#include <stdint.h>

/* Pure host reference model; no M1 registers, reset action, or clock claim.
 * The caller serializes operations in observation order. */
enum {
    M1_WATCHDOG_MODEL_IRQ = 1u << 0,
    M1_WATCHDOG_MODEL_TASK = 1u << 1,
    M1_WATCHDOG_MODEL_EXTERNAL = 1u << 2,
    M1_WATCHDOG_MODEL_ALL = M1_WATCHDOG_MODEL_IRQ |
                           M1_WATCHDOG_MODEL_TASK |
                           M1_WATCHDOG_MODEL_EXTERNAL
};

typedef enum {
    M1_WATCHDOG_MODEL_OK,
    M1_WATCHDOG_MODEL_INVALID,
    M1_WATCHDOG_MODEL_WRONG_GENERATION,
    M1_WATCHDOG_MODEL_DUPLICATE_HEARTBEAT,
    M1_WATCHDOG_MODEL_MISSING_HEARTBEAT,
    M1_WATCHDOG_MODEL_CLOCK_STOPPED,
    M1_WATCHDOG_MODEL_EXPIRED
} m1_watchdog_model_result_t;

/* Public fields are observations only; mutate through the API. */
typedef struct {
    uint64_t generation;       /* Current service ticket, starting at 0. */
    uint32_t observation_tick; /* Advances even if the watchdog clock stops. */
    uint32_t watchdog_tick;    /* Advances only if clock_running. */
    uint32_t timeout_ticks;
    uint32_t remaining_ticks;
    uint32_t required_mask;
    uint32_t seen_mask;
    uint32_t expiry_observation_tick; /* Valid only when expired. */
    uint32_t expiry_watchdog_tick;    /* Valid only when expired. */
    bool clock_running;
    bool expired;
} m1_watchdog_model_t;

/* Both tick readings start at initial_tick. Allows any nonzero timeout and
 * any subset of ALL, including the empty control case. An invalid init does
 * not change the destination. Successful init is the only way to clear expiry.
 * All other operations require a successfully initialized instance. */
bool m1_watchdog_model_init(m1_watchdog_model_t *model, uint32_t timeout_ticks,
                            uint32_t required_mask, uint32_t initial_tick);

/* Change only the watchdog clock gate; this does not erase evidence. */
void m1_watchdog_model_set_clock_running(m1_watchdog_model_t *model, bool running);

/* Advance by an explicit elapsed duration, including zero or multiple 32-bit
 * wraps. Observed ticks wrap modulo 2^32. Expiry is latched at the exact
 * crossing tick (including equality), before a subsequent service can run. */
void m1_watchdog_model_advance(m1_watchdog_model_t *model, uint64_t elapsed_ticks);

/* Record exactly one source for the specified generation. A valid heartbeat
 * may be recorded with the watchdog clock stopped; it never reloads time. */
m1_watchdog_model_result_t m1_watchdog_model_heartbeat(m1_watchdog_model_t *model,
                                                       uint32_t source,
                                                       uint64_t generation);

/* Only a live, running watchdog with all required sources seen for this
 * generation accepts service. It reloads the timer, clears evidence, and
 * increments the ticket (modulo 2^64). Rejected events mutate nothing.
 * A ticket belongs to one initialized run and must not be reused after init. */
m1_watchdog_model_result_t m1_watchdog_model_service(m1_watchdog_model_t *model,
                                                     uint64_t generation);

#endif
