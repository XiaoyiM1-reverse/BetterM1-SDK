#ifndef BETTERM1_TRACE_H
#define BETTERM1_TRACE_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

enum { BM_TRACE_CAPACITY = 128, BM_TRACE_ERROR = 1 };

typedef struct {
    uint32_t timestamp;
    uint16_t event;
    uint16_t flags;
    uint32_t value;
} bm_trace_event_t;

/* Caller-owned, zero-initializable. Serialize ALL accesses, including reads.
 * Treat the fields below as private. No implicit persistence or I/O. */
typedef struct {
    bm_trace_event_t entries[BM_TRACE_CAPACITY];
    bm_trace_event_t first_error;
    uint32_t next, count, overwritten;
} bm_trace_t;

/* Logical reset only: previous entries are not scrubbed. */
void bm_trace_init(bm_trace_t *trace);
void bm_trace_record(bm_trace_t *trace, uint32_t timestamp, uint16_t event,
                     uint16_t flags, uint32_t value);
uint32_t bm_trace_count(const bm_trace_t *trace);
uint32_t bm_trace_overwritten(const bm_trace_t *trace);
/* Oldest entry at index zero. Borrowed pointers: copy before any mutation. */
const bm_trace_event_t *bm_trace_at(const bm_trace_t *trace, uint32_t index);
const bm_trace_event_t *bm_trace_first_error(const bm_trace_t *trace);

#ifdef __cplusplus
}
#endif
#endif
