/* Same foreground owner as debug02/session.c. Compile INSTEAD of yl_online.c:
 * share its actual private slot and transaction state, never a mirrored flag. */
#define yl_request slot_request
#include "../../../YILoader/loader/online/yl_online.c"
#undef yl_request
#include "../debug02/demo.h"
#include "services/debug.h"
#ifdef YL_SD_SNAPSHOT
#include "pins.h"
#include <string.h>
extern int fixed_hello(void),fixed_timer(void);
static unsigned runs;
#endif

#ifndef BUILD_ID
#define BUILD_ID 0x04000001u
#endif
#define PAGE 256u
#define PERIOD_MS 1000u
#define DURATION_MS 300000u
_Static_assert(YL_SINGLE_SLOT == 1 && YL_RAM_MAX == 8192 && YL_RAM_MAX % PAGE == 0,
               "resident04 requires single03 layout");
enum { IDLE, RUNNING, PASS, FAIL, STOPPED };
static struct diagnostic_state {
    uint32_t state, start, elapsed, rounds, page, bad, expected, actual, last;
} test;
static bm_debug_t d;
static uint32_t started, current, terminal, sum, pc;

static uint8_t pattern(uint32_t i)
{
    return (uint8_t)((i * 73u) ^ ((i >> 8) * 151u) ^ 0xa5u);
}

/* First poll at or after each deadline starts a scan. No backlog bursts.
 * A scan begun before 300 s is never the final scan. */
static void verify_page(void)
{
    if (test.state != RUNNING) return;
    test.elapsed = current - test.start;
    if (!test.page) {
        if (test.elapsed < DURATION_MS && test.elapsed - test.last < PERIOD_MS) return;
        test.last = test.elapsed;
    }
    volatile const uint8_t *slot = slots[0];
    for (unsigned i = test.page * PAGE; i < (test.page + 1) * PAGE; ++i) {
        uint8_t v = slot[i];
        if (v != pattern(i)) {
            test.bad = i;
            test.expected = pattern(i);
            test.actual = v;
            test.state = FAIL;
            return;
        }
    }
    if (++test.page == YL_RAM_MAX / PAGE) {
        test.page = 0;
        ++test.rounds;
        if (test.last >= DURATION_MS) test.state = PASS;
    }
}

void demo_init(uint32_t session, uint32_t now)
{
    started = current = now;
    pc = sum = 0;
    test = (struct diagnostic_state){ .bad = UINT32_MAX };
    bm_debug_init(&d, session, now, 30000u);
}

bool demo_poll(uint32_t now, bool connected)
{
    current = now;
    bm_debug_poll(&d, now, connected);
    if (d.state == BM_DEBUG_DONE) return now - terminal < 5000u;
    if (d.state == BM_DEBUG_ENDED) return now - terminal < 250u;
    if (d.state == BM_DEBUG_TIMEOUT) {
        if (test.state == RUNNING) test.state = STOPPED;
        return false;
    }
    verify_page();
    if (d.state != BM_DEBUG_RUN || !connected) return true;
    ++pc;
    if (pc <= 3) {
        sum += pc;
        BM_WATCH_U32(&d, "sum", sum);
        if (pc == 1) { BM_BREAK(&d, 1); }
        else { BM_CHECKPOINT(&d, pc); }
    } else {
        bm_debug_finish(&d);
        terminal = now;
    }
    return true;
}

static void put32(uint8_t *p, uint32_t x)
{
    for (unsigned i = 0; i < 4; ++i) p[i] = (uint8_t)(x >> (8*i));
}

static int diagnostic(uint8_t type, const uint8_t *p, size_t n, uint8_t *out, size_t *len)
{
    if (type == 0x35) {
        if (n) return YL_ARG;
    } else {
        if (type != 0x34 && type != 0x36) return YL_UNSUPPORTED;
        if (n != 8) return YL_ARG;
        if (le32(p) != BUILD_ID || le32(p+4) != d.session) return YL_STATE;
        if (type == 0x34) {
            if ((d.state != BM_DEBUG_WAIT && d.state != BM_DEBUG_PAUSED) ||
                pending.size || published || test.state != IDLE) return YL_STATE;
            test.state = RUNNING;
            volatile uint8_t *slot = slots[0];
            for (unsigned i = 0; i < YL_RAM_MAX; ++i) slot[i] = pattern(i);
            test.start = current;
        } else {
            if (test.state != RUNNING) return YL_STATE;
            test.state = STOPPED;
        }
    }
    const uint32_t fields[] = {0x344d4152u, BUILD_ID, d.session, test.state, test.elapsed,
        test.rounds, test.page, test.bad, test.expected, test.actual, YL_RAM_MAX, PAGE};
    for (unsigned i = 0; i < sizeof fields / 4; ++i) put32(out + 4*i, fields[i]);
    *len = sizeof fields;
    return YL_OK;
}

int debug_request(uint8_t type, const uint8_t *p, size_t n, uint8_t *out, size_t *len)
{
    if (!len) return YL_ARG;
    *len = 0;
    if (!out || (n && !p)) return YL_ARG;
#ifdef YL_SD_SNAPSHOT
    if (type == 0x37) {
        if (n!=9 || !p || le32(p)!=BUILD_ID || le32(p+4)!=d.session || p[8]>1) return YL_ARG;
        unsigned id=p[8];
        if (test.state!=PASS || pending.size || d.state!=BM_DEBUG_WAIT || runs!=id) return YL_STATE;
        if (!id) {
            if (published!=sizeof ref_hello || memcmp(slots[0],ref_hello,sizeof ref_hello)) return YL_HASH;
        } else {
            extern int snapshot_matches(const unsigned char *,uint32_t);
            if (!snapshot_matches(ref_timer,sizeof ref_timer)) return YL_HASH;
        }
        int result=id ? fixed_timer() : fixed_hello();
        ++runs;
        put32(out,d.session);put32(out+4,runs);put32(out+8,(uint32_t)result);*len=12;
        return YL_OK;
    }
#endif
    if (type >= 0x34) return diagnostic(type, p, n, out, len);
    if (type == 0x30) {
        if (n) return YL_ARG;
    } else {
        if (type < BM_DEBUG_CONTINUE || type > BM_DEBUG_END) return YL_UNSUPPORTED;
        if (n != 12) return YL_ARG;
        if (test.state == RUNNING || le32(p) != BUILD_ID ||
            !bm_debug_command(&d, le32(p+4), le32(p+8), (bm_debug_cmd_t)type)) return YL_STATE;
        if (type == BM_DEBUG_END) terminal = current;
    }
    put32(out, 0x32474244u);
    put32(out+4, BUILD_ID);
    put32(out+8, d.session);
    put32(out+12, d.hit);
    out[16] = d.state == BM_DEBUG_WAIT ? BM_DEBUG_PAUSED : d.state;
    put32(out+17, d.state == BM_DEBUG_TIMEOUT ? UINT32_MAX : 0);
    put32(out+21, d.id);
    put32(out+25, d.line);
    put32(out+29, d.watch_value);
    put32(out+33, current - started);
    *len = 37;
    return YL_OK;
}

int yl_request(uint8_t type, const uint8_t *p, size_t n, uint8_t *out, size_t *len)
{
    if (test.state == RUNNING && type == 0x21) {
        if (!len) return YL_ARG;
        *len = 0;
        return YL_STATE;
    }
    return slot_request(type, p, n, out, len);
}
