#include "betterm1/log.h"

_Static_assert(BETTERM1_LOG_CAPACITY >= 2u, "ring needs a sentinel byte");

static uint8_t log_queue[BETTERM1_LOG_CAPACITY];
static volatile size_t log_head;
static volatile size_t log_tail;
static volatile uint32_t log_drop;
static betterm1_log_sink_fn log_sink;
static void *log_ctx;

void betterm1_log_init(betterm1_log_sink_fn sink, void *ctx) {
    log_head = 0u;
    log_tail = 0u;
    log_drop = 0u;
    log_sink = sink;
    log_ctx = ctx;
}

size_t betterm1_log_write(const void *data, size_t size) {
    const uint8_t *src = (const uint8_t *)data;
    const size_t head = log_head, tail = log_tail;
    const size_t used = head >= tail ? head - tail : BETTERM1_LOG_CAPACITY - (tail - head);
    if (src == (const uint8_t *)0 || size == 0u) return 0u;
    if (size > BETTERM1_LOG_CAPACITY - 1u - used) {
        ++log_drop;
        return 0u;
    }
    size_t next = head;
    for (size_t i = 0; i < size; ++i) {
        log_queue[next] = src[i];
        if (++next == BETTERM1_LOG_CAPACITY) next = 0;
    }
    log_head = next;
    return size;
}

size_t betterm1_log_try_drain(betterm1_log_try_sink_fn sink, void *ctx, size_t budget) {
    const size_t start = log_tail, end = log_head;
    if (!sink || !budget || start == end) return 0u;
    size_t n = end > start ? end - start : BETTERM1_LOG_CAPACITY - start;
    if (n > budget) n = budget;
    const size_t accepted = sink((const char *)&log_queue[start], n, ctx);
    if (accepted > n) return 0u;
    log_tail = start + accepted == BETTERM1_LOG_CAPACITY ? 0u : start + accepted;
    return accepted;
}

static size_t forward_all(const char *data, size_t size, void *ctx) {
    log_sink(data, size, ctx);
    return size;
}

size_t betterm1_log_drain(void) {
    size_t count = 0u, n;
    if (!log_sink) return 0u;
    while ((n = betterm1_log_try_drain(forward_all, log_ctx, BETTERM1_LOG_CAPACITY)) != 0u)
        count += n;
    return count;
}

uint32_t betterm1_log_dropped(void) { return log_drop; }
