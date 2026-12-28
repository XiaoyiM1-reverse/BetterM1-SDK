#define LOG_TAG "host"
#include "betterm1/log_easylogger.h"
#include "betterm1/log.h"
#include <string.h>

#define CHECK(expr) do { if (!(expr)) return __LINE__; } while (0)
static char out[BETTERM1_LOG_CAPACITY];
static size_t used;
static char long_text[512];
static void sink(const char *p, size_t n, void *ctx) {
    (void)ctx;
    memcpy(out + used, p, n);
    used += n;
}

int main(void) {
    const char expected[] = "I/host     ready 7\n";
    size_t i;
    betterm1_log_init(sink, NULL);
    CHECK(!betterm1_log_set_tag_level("host", ELOG_FILTER_LVL_ALL));
    CHECK(elog_init() == ELOG_NO_ERR);
    elog_set_fmt(ELOG_LVL_INFO, ELOG_FMT_LVL | ELOG_FMT_TAG);
    elog_set_output_enabled(true);
    log_i("ready %d", 7);
    CHECK(used == 0);
    CHECK(betterm1_log_drain() == sizeof(expected) - 1);
    CHECK(used == sizeof(expected) - 1);
    CHECK(memcmp(out, expected, used) == 0);
    used = 0;
    CHECK(!betterm1_log_set_tag_level(NULL, ELOG_LVL_WARN));
    CHECK(!betterm1_log_set_tag_level("", ELOG_LVL_WARN));
    CHECK(!betterm1_log_set_tag_level("0123456789abcdefx", ELOG_LVL_WARN));
    CHECK(!betterm1_log_set_tag_level("host", ELOG_LVL_TOTAL_NUM));
    CHECK(betterm1_log_set_tag_level("host", ELOG_LVL_ERROR));
    CHECK(betterm1_log_set_tag_level("0123456789abcdef", ELOG_LVL_WARN));
    CHECK(!betterm1_log_set_tag_level("uart", ELOG_LVL_WARN));
    log_i("filtered");
    log_w("filtered");
    elog_info("uart", "pass");
    CHECK(betterm1_log_drain() == sizeof("I/uart     pass\n") - 1);
    CHECK(!memcmp(out, "I/uart     pass\n", used));
    used = 0;
    CHECK(betterm1_log_set_tag_level("host", ELOG_LVL_WARN));
    elog_set_fmt(ELOG_LVL_WARN, ELOG_FMT_LVL | ELOG_FMT_TAG);
    log_w("pass");
    CHECK(betterm1_log_drain() == sizeof("W/host     pass\n") - 1);
    CHECK(!memcmp(out, "W/host     pass\n", used));
    CHECK(betterm1_log_set_tag_level("host", ELOG_FILTER_LVL_ALL));
    CHECK(betterm1_log_set_tag_level("uart", ELOG_LVL_ERROR));
    CHECK(!betterm1_log_dropped());

    memset(long_text, 'x', sizeof(long_text) - 1);
    for (i = 0; i < 32; ++i) {
        used = 0;
        log_i("%s", long_text);
        CHECK(!used && betterm1_log_drain() == ELOG_LINE_BUF_SIZE);
        CHECK(used == ELOG_LINE_BUF_SIZE && out[used - 1] == '\n');
        CHECK(!memcmp(out, "I/host     ", sizeof("I/host     ") - 1));
        CHECK(!memcmp(out + sizeof("I/host     ") - 1, long_text, used - sizeof("I/host     ")));
    }
    used = 0;
    for (i = 0; i < BETTERM1_LOG_CAPACITY; ++i) log_i("ready %d", 7);
    CHECK(betterm1_log_dropped() == BETTERM1_LOG_CAPACITY -
        (BETTERM1_LOG_CAPACITY - 1) / (sizeof(expected) - 1));
    CHECK(!used);
    CHECK(betterm1_log_drain() == (BETTERM1_LOG_CAPACITY - 1) / (sizeof(expected) - 1) * (sizeof(expected) - 1));
    for (i = 0; i < used; i += sizeof(expected) - 1)
        CHECK(!memcmp(out + i, expected, sizeof(expected) - 1));
    elog_deinit();
    CHECK(!betterm1_log_set_tag_level("host", ELOG_FILTER_LVL_ALL));
    return 0;
}
