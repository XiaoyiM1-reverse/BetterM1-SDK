#ifndef BETTERM1_SERVICES_HEALTH_H
#define BETTERM1_SERVICES_HEALTH_H

#ifndef BM_HEALTH_ENABLED
#define BM_HEALTH_ENABLED 0
#endif

#if BM_HEALTH_ENABLED
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif

/* Zero-initialize one per clock/stack. Single owner, read fields directly. */
typedef struct {
    uint64_t elapsed_ticks, busy_ticks;
    uint32_t samples, wraps, last_tick, last_id;
    uint32_t max_gap_ticks, max_from_id, max_to_id;
    size_t stack_bytes, peak_used_bytes;
    bool busy;
} bm_health_t;

/* busy labels the interval STARTING at tick. Adjacent ticks < 2^32 apart.
 * False on null or sample count exhausted; start a new zeroed window. */
bool bm_health_sample(bm_health_t *h, uint32_t tick, uint32_t id, bool busy);

/* Read only the caller's inactive, pre-painted descending stack, low address
 * first. The region must be stable and disjoint from h. Zero size, null or
 * a changed capacity fails without modifying the summary. */
bool bm_health_stack(bm_health_t *h, const unsigned char *low, size_t bytes,
                     unsigned char paint);

#ifdef __cplusplus
}
#endif
#define BM_HEALTH_SAMPLE(h, tick, id, busy) ((void)bm_health_sample((h), (tick), (id), (busy)))
#define BM_HEALTH_STACK(h, low, bytes, paint) ((void)bm_health_stack((h), (low), (bytes), (paint)))
#else
#define BM_HEALTH_SAMPLE(h, tick, id, busy) ((void)0)
#define BM_HEALTH_STACK(h, low, bytes, paint) ((void)0)
#endif
#endif
