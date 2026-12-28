#include "betterm1/log.h"
#include <string.h>

#define CHECK(expr) do { if (!(expr)) return __LINE__; } while (0)
static char out[BETTERM1_LOG_CAPACITY];
static void sink(const char *p, size_t n, void *ctx) {
    size_t *used = ctx;
    memcpy(out + *used, p, n);
    *used += n;
}

static size_t calls, limit, offered;
static size_t try_sink(const char *p, size_t n, void *ctx) {
    ++calls;
    offered = n;
    if (limit == SIZE_MAX) return n + 1u; /* invalid reply */
    if (n > limit) n = limit;
    sink(p, n, ctx);
    return n;
}

/* Compare against a linear FIFO, including busy and partial consumer turns. */
static int stress(void) {
    char fifo[BETTERM1_LOG_CAPACITY], data[37];
    size_t pending = 0, used = 0;
    uint32_t drops = 0;
    betterm1_log_init(NULL, NULL);
    CHECK(!betterm1_log_try_drain(try_sink, &used, 1) && calls == 0);
    for (size_t i = 0; i < 20000; ++i) {
        size_t n = 1u + i % sizeof(data);
        memset(data, (int)(i % 251u), n);
        if (n >= sizeof(fifo) - pending) {
            CHECK(!betterm1_log_write(data, n));
            ++drops;
        } else {
            CHECK(betterm1_log_write(data, n) == n);
            memcpy(fifo + pending, data, n);
            pending += n;
        }
        CHECK(betterm1_log_dropped() == drops);
        const size_t budget = i % 41u;
        limit = i % 53u == 0 ? SIZE_MAX : i % 23u;
        calls = used = offered = 0;
        n = betterm1_log_try_drain(try_sink, &used, budget);
        CHECK(calls == (size_t)(pending && budget));
        CHECK(offered <= budget && offered <= pending);
        CHECK(n == used && n == (limit == SIZE_MAX ? 0 : limit < offered ? limit : offered));
        CHECK(!memcmp(out, fifo, n));
        pending -= n;
        memmove(fifo, fifo + n, pending);
    }
    limit = sizeof(fifo);
    used = 0;
    while (betterm1_log_try_drain(try_sink, &used, limit)) {}
    CHECK(drops && used == pending && !memcmp(out, fifo, pending));
    return 0;
}

int main(void) {
    char in[BETTERM1_LOG_CAPACITY];
    size_t used = 0;
    size_t i;
    for (i = 0; i < sizeof(in); ++i) in[i] = (char)(i % 113u);
    betterm1_log_init(sink, &used);
    CHECK(betterm1_log_drain() == 0);
    CHECK(betterm1_log_write(in, sizeof(in)) == 0);
    CHECK(betterm1_log_dropped() == 1);
    CHECK(betterm1_log_write(in, sizeof(in) - 1) == sizeof(in) - 1);
    CHECK(betterm1_log_write("!", 1) == 0);
    CHECK(betterm1_log_dropped() == 2);
    CHECK(betterm1_log_drain() == sizeof(in) - 1);
    CHECK(used == sizeof(in) - 1 && memcmp(in, out, used) == 0);
    used = 0;
    const size_t wrap = sizeof(in) > 4 ? 4 : sizeof(in) - 1;
    CHECK(betterm1_log_write("wrap", wrap) == wrap);
    CHECK(betterm1_log_drain() == wrap && used == wrap);
    CHECK(memcmp(out, "wrap", wrap) == 0);
    betterm1_log_init(NULL, NULL);
    CHECK(betterm1_log_dropped() == 0);
    CHECK(betterm1_log_write(NULL, 1) == 0);
    CHECK(betterm1_log_write(in, 1) == 1);
    CHECK(betterm1_log_drain() == 0);
    return stress();
}
