#include "demo.h"
#include "services/debug.h"
#include "yl_online.h"

#define BUILD_ID 0x02000001u
#define OFFLINE_MS 30000u
#define DONE_MS 5000u
#define END_DRAIN_MS 250u

static bm_debug_t d;
static uint32_t started, current, terminal, sum, pc;

void demo_init(uint32_t session, uint32_t now)
{
    started = current = now;
    pc = sum = 0;
    bm_debug_init(&d, session, now, OFFLINE_MS);
}

/* One foreground step per poll. The USB stack runs even at a breakpoint. */
bool demo_poll(uint32_t now, bool connected)
{
    current = now;
    bm_debug_poll(&d, now, connected);
    if (d.state == BM_DEBUG_DONE) return now - terminal < DONE_MS;
    if (d.state == BM_DEBUG_ENDED) return now - terminal < END_DRAIN_MS;
    if (d.state == BM_DEBUG_TIMEOUT) return false;
    if (d.state != BM_DEBUG_RUN || !connected) return true;
    switch (++pc) {
    case 1:
        sum += 1;
        BM_WATCH_U32(&d, "sum", sum);
        BM_BREAK(&d, 1);
        break;
    case 2:
        sum += 2;
        BM_WATCH_U32(&d, "sum", sum);
        BM_CHECKPOINT(&d, 2);
        break;
    case 3:
        sum += 3;
        BM_WATCH_U32(&d, "sum", sum);
        BM_CHECKPOINT(&d, 3);
        break;
    default:
        bm_debug_finish(&d);
        terminal = now;
    }
    return true;
}

static uint32_t get32(const uint8_t *p)
{
    return p[0] | (uint32_t)p[1]<<8 | (uint32_t)p[2]<<16 | (uint32_t)p[3]<<24;
}

static void put32(uint8_t *p, uint32_t x)
{
    for (unsigned i = 0; i < 4; ++i) p[i] = (uint8_t)(x >> (8*i));
}

int debug_request(uint8_t type, const uint8_t *payload, size_t n,
                  uint8_t *out, size_t *out_n)
{
    if (!out_n) return YL_ARG;
    *out_n = 0;
    if (!out || (n && !payload)) return YL_ARG;
    if (type == 0x30) {
        if (n) return YL_ARG;
    } else {
        if (type < BM_DEBUG_CONTINUE || type > BM_DEBUG_END) return YL_UNSUPPORTED;
        if (n != 12) return YL_ARG;
        if (get32(payload) != BUILD_ID ||
            !bm_debug_command(&d, get32(payload+4), get32(payload+8), (bm_debug_cmd_t)type))
            return YL_STATE;
        if (type == BM_DEBUG_END) terminal = current;
    }
    put32(out, 0x32474244u); /* DBG2 */
    put32(out+4, BUILD_ID);
    put32(out+8, d.session);
    put32(out+12, d.hit);
    out[16] = d.state == BM_DEBUG_WAIT ? BM_DEBUG_PAUSED : d.state;
    put32(out+17, d.state == BM_DEBUG_TIMEOUT ? UINT32_MAX : 0);
    put32(out+21, d.id);
    put32(out+25, d.line);
    put32(out+29, d.watch_value);
    put32(out+33, current - started);
    *out_n = 37;
    return YL_OK;
}
