#include "betterm1/log.h"
#include <string.h>

#define CHECK(expr) do { if (!(expr)) return __LINE__; } while (0)
static char out[BETTERM1_LOG_CAPACITY];
static void sink(const char *p, size_t n, void *ctx) {
    size_t *used = ctx;
    memcpy(out + *used, p, n);
    *used += n;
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
    CHECK(betterm1_log_write("wrap", 4) == 4);
    CHECK(betterm1_log_drain() == 4 && used == 4);
    CHECK(memcmp(out, "wrap", 4) == 0);
    betterm1_log_init(NULL, NULL);
    CHECK(betterm1_log_dropped() == 0);
    CHECK(betterm1_log_write(NULL, 1) == 0);
    CHECK(betterm1_log_write(in, 1) == 1);
    CHECK(betterm1_log_drain() == 0);
    return 0;
}
