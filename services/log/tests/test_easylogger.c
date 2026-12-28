#define LOG_TAG "host"
#include <elog.h>
#include "betterm1/log.h"
#include <string.h>

#define CHECK(expr) do { if (!(expr)) return __LINE__; } while (0)
static char out[BETTERM1_LOG_CAPACITY];
static size_t used;
static void sink(const char *p, size_t n, void *ctx) {
    (void)ctx;
    memcpy(out + used, p, n);
    used += n;
}

int main(void) {
    const char expected[] = "I/host     ready 7\n";
    size_t i;
    betterm1_log_init(sink, NULL);
    CHECK(elog_init() == ELOG_NO_ERR);
    elog_set_fmt(ELOG_LVL_INFO, ELOG_FMT_LVL | ELOG_FMT_TAG);
    elog_set_output_enabled(true);
    log_i("ready %d", 7);
    CHECK(used == 0);
    CHECK(betterm1_log_drain() == sizeof(expected) - 1);
    CHECK(used == sizeof(expected) - 1);
    CHECK(memcmp(out, expected, used) == 0);
    for (i = 0; i < BETTERM1_LOG_CAPACITY; ++i) log_i("ready %d", 7);
    CHECK(betterm1_log_dropped() == BETTERM1_LOG_CAPACITY -
        (BETTERM1_LOG_CAPACITY - 1) / (sizeof(expected) - 1));
    elog_deinit();
    return 0;
}
