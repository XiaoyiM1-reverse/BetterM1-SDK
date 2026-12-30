#include "services/debug.h"

void bm_debug_init(bm_debug_t *d, uint32_t session, uint32_t now_ms, uint32_t timeout_ms)
{
    d->state = session && timeout_ms ? BM_DEBUG_WAIT : BM_DEBUG_TIMEOUT;
    d->session = session;
    d->hit = 1;
    d->id = 0;
    d->line = 0;
    d->file = "";
    d->function = "";
    d->watch_name = "";
    d->watch_value = 0;
    d->offline_ms = now_ms;
    d->timeout_ms = timeout_ms;
    d->offline = true;
    d->stepping = false;
}

static bool active(const bm_debug_t *d)
{
    return d->state == BM_DEBUG_WAIT || d->state == BM_DEBUG_PAUSED || d->state == BM_DEBUG_RUN;
}

void bm_debug_poll(bm_debug_t *d, uint32_t now_ms, bool connected)
{
    if (!active(d)) return;
    if (d->offline && now_ms - d->offline_ms >= d->timeout_ms) {
        d->state = BM_DEBUG_TIMEOUT;
        d->stepping = false;
        return;
    }
    if (!connected && !d->offline) d->offline_ms = now_ms;
    d->offline = !connected;
}

bool bm_debug_command(bm_debug_t *d, uint32_t session, uint32_t hit, bm_debug_cmd_t cmd)
{
    if (session != d->session || hit != d->hit) return false;
    const bool paused = d->state == BM_DEBUG_WAIT || d->state == BM_DEBUG_PAUSED;
    if (cmd == BM_DEBUG_END && (paused || d->state == BM_DEBUG_DONE)) {
        d->state = BM_DEBUG_ENDED;
        d->stepping = false;
        return true;
    }
    if (!paused) return false;
    if (cmd != BM_DEBUG_CONTINUE && cmd != BM_DEBUG_STEP) return false;
    d->stepping = cmd == BM_DEBUG_STEP;
    d->state = BM_DEBUG_RUN;
    return true;
}

/* Exhaustion closes the session instead of recycling an old control token. */
static void stop_at(bm_debug_t *d, bm_debug_state_t state)
{
    d->stepping = false;
    if (d->hit == UINT32_MAX) {
        d->state = BM_DEBUG_TIMEOUT;
        return;
    }
    ++d->hit;
    d->state = state;
}

void bm_debug_mark(bm_debug_t *d, uint32_t id, const char *file, const char *function,
                   uint32_t line, bool stop)
{
    if (d->state != BM_DEBUG_RUN) return;
    d->id = id;
    d->line = line;
    d->file = file;
    d->function = function;
    if (stop || d->stepping) stop_at(d, BM_DEBUG_PAUSED);
}

void bm_debug_watch_u32(bm_debug_t *d, const char *name, uint32_t value)
{
    if (d->state != BM_DEBUG_RUN) return;
    d->watch_name = name;
    d->watch_value = value;
}

void bm_debug_finish(bm_debug_t *d)
{
    if (d->state == BM_DEBUG_RUN) stop_at(d, BM_DEBUG_DONE);
}
