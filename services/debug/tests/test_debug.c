#include "services/debug.h"
#include <stdio.h>
#include <string.h>

#define CHECK(x) do { if (!(x)) { fprintf(stderr, "line %d: %s\n", __LINE__, #x); return 1; } } while (0)

int main(void)
{
    bm_debug_t d;
    bm_debug_init(&d, 12, 100, 50);
    CHECK(d.state == BM_DEBUG_WAIT && d.hit == 1 && d.id == 0);
    bm_debug_poll(&d, 105, true);
    BM_BREAK(&d, 99);
    BM_WATCH_U32(&d, "x", 99);
    bm_debug_finish(&d);
    CHECK(d.state == BM_DEBUG_WAIT && d.id == 0 && d.watch_value == 0);
    CHECK(!bm_debug_command(&d, 11, 1, BM_DEBUG_CONTINUE));
    CHECK(!bm_debug_command(&d, 12, 0, BM_DEBUG_END));
    CHECK(!bm_debug_command(&d, 12, 1, (bm_debug_cmd_t)0x30));
    CHECK(bm_debug_command(&d, 12, 1, BM_DEBUG_CONTINUE));
    CHECK(!bm_debug_command(&d, 12, 1, BM_DEBUG_END));
    CHECK(!bm_debug_command(&d, 12, 1, BM_DEBUG_STEP));
    BM_CHECKPOINT(&d, 1);
    CHECK(d.state == BM_DEBUG_RUN && d.id == 1);
    unsigned n = 0;
    BM_BREAK_IF(&d, 2, n++);
    CHECK(d.state == BM_DEBUG_RUN && n == 1 && d.id == 2);
    BM_WATCH_U32(&d, "n", ++n);
    const uint32_t line = __LINE__ + 1;
    BM_BREAK_IF(&d, 3, n == 2);
    CHECK(d.state == BM_DEBUG_PAUSED && d.hit == 2 && d.line == line);
    CHECK(!strcmp(d.file, __FILE__) && !strcmp(d.function, "main"));
    BM_BREAK(&d, 4);
    BM_WATCH_U32(&d, "new", 5);
    CHECK(d.id == 3 && d.watch_value == 2 && !strcmp(d.watch_name, "n"));
    CHECK(!bm_debug_command(&d, 12, 1, BM_DEBUG_CONTINUE));
    CHECK(bm_debug_command(&d, 12, 2, BM_DEBUG_STEP));
    BM_WATCH_U32(&d, "new", UINT32_MAX);
    CHECK(d.state == BM_DEBUG_RUN && d.watch_value == UINT32_MAX);
    BM_CHECKPOINT(&d, 5);
    CHECK(d.state == BM_DEBUG_PAUSED && d.hit == 3 && d.id == 5);
    CHECK(!bm_debug_command(&d, 12, 2, BM_DEBUG_STEP));
    CHECK(bm_debug_command(&d, 12, 3, BM_DEBUG_CONTINUE));
    BM_CHECKPOINT(&d, 6);
    CHECK(d.state == BM_DEBUG_RUN);
    BM_BREAK(&d, 7);
    CHECK(d.state == BM_DEBUG_PAUSED && d.hit == 4);
    CHECK(bm_debug_command(&d, 12, 4, BM_DEBUG_STEP));
    bm_debug_finish(&d);
    bm_debug_finish(&d);
    bm_debug_poll(&d, 110, false);
    bm_debug_poll(&d, 5000, false);
    CHECK(d.state == BM_DEBUG_DONE && d.hit == 5 && d.id == 7);
    CHECK(!bm_debug_command(&d, 12, 4, BM_DEBUG_END));
    CHECK(!bm_debug_command(&d, 12, 5, BM_DEBUG_STEP));
    CHECK(bm_debug_command(&d, 12, 5, BM_DEBUG_END));
    CHECK(!bm_debug_command(&d, 12, 5, BM_DEBUG_END));
    CHECK(d.state == BM_DEBUG_ENDED);

    bm_debug_init(&d, 13, UINT32_MAX - 3, 5);
    bm_debug_poll(&d, 0, false);
    CHECK(d.state == BM_DEBUG_WAIT);
    bm_debug_poll(&d, 1, true);
    CHECK(d.state == BM_DEBUG_TIMEOUT);
    CHECK(!bm_debug_command(&d, 13, 1, BM_DEBUG_CONTINUE));
    bm_debug_init(&d, 14, 0, 10);
    bm_debug_poll(&d, 1, true);
    bm_debug_poll(&d, 1000, false);
    bm_debug_poll(&d, 1009, true);
    CHECK(bm_debug_command(&d, 14, 1, BM_DEBUG_CONTINUE));
    bm_debug_poll(&d, 1010, false);
    bm_debug_poll(&d, 1019, false);
    CHECK(d.state == BM_DEBUG_RUN);
    bm_debug_poll(&d, 1020, false);
    CHECK(d.state == BM_DEBUG_TIMEOUT);
    bm_debug_init(&d, 0, 0, 1);
    CHECK(d.state == BM_DEBUG_TIMEOUT);
    bm_debug_init(&d, 15, 0, 0);
    CHECK(d.state == BM_DEBUG_TIMEOUT);
    bm_debug_init(&d, 16, 0, 1);
    CHECK(bm_debug_command(&d, 16, 1, BM_DEBUG_END));
    bm_debug_init(&d, 17, 0, 1);
    CHECK(bm_debug_command(&d, 17, 1, BM_DEBUG_STEP));
    BM_BREAK_IF(&d, 1, false);
    CHECK(d.state == BM_DEBUG_PAUSED && d.hit == 2);
    CHECK(bm_debug_command(&d, 17, 2, BM_DEBUG_END));
    bm_debug_init(&d, 18, 0, 1);
    CHECK(bm_debug_command(&d, 18, 1, BM_DEBUG_STEP));
    d.hit = UINT32_MAX;
    BM_CHECKPOINT(&d, 1);
    CHECK(d.state == BM_DEBUG_TIMEOUT && d.hit == UINT32_MAX);
    return 0;
}
