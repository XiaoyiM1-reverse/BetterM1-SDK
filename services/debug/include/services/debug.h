#ifndef BETTERM1_SERVICES_DEBUG_H
#define BETTERM1_SERVICES_DEBUG_H

#ifndef BM_DEBUG_ENABLED
#define BM_DEBUG_ENABLED 0
#endif

#if BM_DEBUG_ENABLED
#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef enum {
    BM_DEBUG_WAIT = 0, /* report as PAUSED on DBG2 */
    BM_DEBUG_RUN = 1,
    BM_DEBUG_PAUSED = 2,
    BM_DEBUG_DONE = 3,
    BM_DEBUG_TIMEOUT = 4,
    BM_DEBUG_ENDED = 5
} bm_debug_state_t;

typedef enum {
    BM_DEBUG_CONTINUE = 0x31,
    BM_DEBUG_STEP = 0x32,
    BM_DEBUG_END = 0x33
} bm_debug_cmd_t;

/* Single main-loop owner. Snapshot fields are read-only to callers. */
typedef struct {
    bm_debug_state_t state;
    uint32_t session, hit;
    uint32_t id, line;
    const char *file, *function;
    const char *watch_name; /* borrowed static string */
    uint32_t watch_value;
    uint32_t offline_ms, timeout_ms;
    bool offline, stepping;
} bm_debug_t;

/* Supply a fresh nonzero session and a positive disconnect budget. */
void bm_debug_init(bm_debug_t *d, uint32_t session, uint32_t now_ms, uint32_t timeout_ms);
void bm_debug_poll(bm_debug_t *d, uint32_t now_ms, bool connected);
/* The transport must validate frame, payload length and build before dispatch. */
bool bm_debug_command(bm_debug_t *d, uint32_t session, uint32_t hit, bm_debug_cmd_t cmd);
void bm_debug_finish(bm_debug_t *d);
void bm_debug_mark(bm_debug_t *d, uint32_t id, const char *file, const char *function,
                   uint32_t line, bool stop);
void bm_debug_watch_u32(bm_debug_t *d, const char *name, uint32_t value);

#ifdef __cplusplus
}
#endif

/* Return to the event loop after a marker; never wait inside these macros. */
#define BM_BREAK_IF(d, id, cond) \
    bm_debug_mark((d), (id), __FILE__, __func__, __LINE__, !!(cond))
#define BM_BREAK(d, id) BM_BREAK_IF((d), (id), true)
#define BM_CHECKPOINT(d, id) BM_BREAK_IF((d), (id), false)
#define BM_WATCH_U32(d, name, value) bm_debug_watch_u32((d), (name), (uint32_t)(value))
#else
#define BM_BREAK_IF(d, id, cond) ((void)0)
#define BM_BREAK(d, id) ((void)0)
#define BM_CHECKPOINT(d, id) ((void)0)
#define BM_WATCH_U32(d, name, value) ((void)0)
#endif
#endif
