#include "betterm1/trace.h"

static bm_trace_t ring;

int main(void)
{
    bm_trace_init(0);
    bm_trace_record(0, 0, 0, BM_TRACE_ERROR, 0);
    if (bm_trace_first_error(0) || bm_trace_count(0) || bm_trace_overwritten(0) ||
        bm_trace_at(0, 0)) return 1;
    if (bm_trace_at(&ring, 0) || bm_trace_first_error(&ring)) return 2;
    for (uint32_t i = 0; i < 400; ++i) {
        bm_trace_record(&ring, i - 2u, (uint16_t)i, i == 1 || i == 300 ? 3 : 2, ~i);
        uint32_t n = i < 128 ? i + 1 : 128;
        if (bm_trace_count(&ring) != n || bm_trace_overwritten(&ring) != i + 1 - n ||
            bm_trace_at(&ring, n) || bm_trace_at(&ring, UINT32_MAX)) return 3;
        for (uint32_t j = 0; j < n; ++j) {
            const bm_trace_event_t *e = bm_trace_at(&ring, j);
            uint32_t k = i + 1 - n + j;
            if (!e || e->timestamp != k - 2u || e->event != k || e->value != ~k ||
                e->flags != (k == 1 || k == 300 ? 3 : 2)) return 4;
        }
    }
    const bm_trace_event_t *first = bm_trace_first_error(&ring);
    if (!first || first->event != 1 || first->flags != 3 || first->timestamp != UINT32_MAX ||
        first->value != ~1u) return 5;
    ring.overwritten = UINT32_MAX - 1u;
    bm_trace_record(&ring, 0, 0, 0, 0);
    bm_trace_record(&ring, 0, 0, 0, 0);
    if (bm_trace_overwritten(&ring) != UINT32_MAX) return 6;
    bm_trace_init(&ring);
    if (bm_trace_first_error(&ring) || bm_trace_at(&ring, 0) ||
        bm_trace_count(&ring) || bm_trace_overwritten(&ring)) return 7;
    bm_trace_record(&ring, 0, 0, BM_TRACE_ERROR, 0);
    first = bm_trace_first_error(&ring);
    if (!first || first->value || first->event || first->timestamp) return 8;
    return 0;
}
