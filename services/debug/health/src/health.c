#include <services/health.h>

bool bm_health_sample(bm_health_t *h, uint32_t tick, uint32_t id, bool busy)
{
    if (!h || h->samples == UINT32_MAX) return false;
    if (h->samples != 0) {
        const uint32_t gap = tick - h->last_tick;
        if (tick < h->last_tick) ++h->wraps;
        /* At most UINT32_MAX-1 gaps, each at most UINT32_MAX ticks. */
        h->elapsed_ticks += gap;
        if (h->busy) h->busy_ticks += gap;
        if (h->samples == 1 || gap > h->max_gap_ticks) {
            h->max_gap_ticks = gap;
            h->max_from_id = h->last_id;
            h->max_to_id = id;
        }
    }
    ++h->samples;
    h->last_tick = tick;
    h->last_id = id;
    h->busy = busy;
    return true;
}

bool bm_health_stack(bm_health_t *h, const unsigned char *low, size_t bytes,
                     unsigned char paint)
{
    if (!h || !low || !bytes || (h->stack_bytes && h->stack_bytes != bytes))
        return false;
    size_t free_bytes = 0;
    while (free_bytes < bytes && low[free_bytes] == paint) ++free_bytes;
    const size_t used = bytes - free_bytes;
    h->stack_bytes = bytes;
    if (used > h->peak_used_bytes) h->peak_used_bytes = used;
    return true;
}
