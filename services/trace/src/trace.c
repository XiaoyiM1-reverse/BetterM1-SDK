#include "betterm1/trace.h"
#include <stddef.h>

_Static_assert(sizeof(bm_trace_event_t) == 12, "trace entry layout");
_Static_assert(sizeof(bm_trace_t) <= 2048, "trace RAM budget");

void bm_trace_init(bm_trace_t *trace)
{
    if (!trace) return;
    trace->next = trace->count = trace->overwritten = 0;
    trace->first_error.flags = 0;
}

void bm_trace_record(bm_trace_t *trace, uint32_t timestamp, uint16_t event,
                     uint16_t flags, uint32_t value)
{
    if (!trace) return;
    bm_trace_event_t *slot = &trace->entries[trace->next];
    slot->timestamp = timestamp;
    slot->event = event;
    slot->flags = flags;
    slot->value = value;
    if ((flags & BM_TRACE_ERROR) && !(trace->first_error.flags & BM_TRACE_ERROR))
        trace->first_error = *slot;
    trace->next = (trace->next + 1u) % BM_TRACE_CAPACITY;
    if (trace->count < BM_TRACE_CAPACITY) ++trace->count;
    else if (trace->overwritten < UINT32_MAX) ++trace->overwritten;
}

uint32_t bm_trace_count(const bm_trace_t *trace)
{
    return trace ? trace->count : 0;
}

uint32_t bm_trace_overwritten(const bm_trace_t *trace)
{
    return trace ? trace->overwritten : 0;
}

const bm_trace_event_t *bm_trace_at(const bm_trace_t *trace, uint32_t index)
{
    if (!trace || index >= trace->count) return NULL;
    return &trace->entries[(trace->next + BM_TRACE_CAPACITY - trace->count + index)
                           % BM_TRACE_CAPACITY];
}

const bm_trace_event_t *bm_trace_first_error(const bm_trace_t *trace)
{
    return trace && (trace->first_error.flags & BM_TRACE_ERROR) ? &trace->first_error : NULL;
}
