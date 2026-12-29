#include "bsp/m1_timer_channel.h"
#include <stdio.h>
#include <stdlib.h>

/* Keep checks active in Release host builds. */
#define CHECK(expr) do { if (!(expr)) { \
    fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #expr); exit(1); \
} } while (0)

static void arithmetic(void)
{
    uint32_t m, start, d, result = 0;
    uint64_t out = 0;
    for (m = 2; m <= 65; ++m) {
        for (start = 0; start < m; ++start) {
            for (d = 0; d < m; ++d) {
                CHECK(m1_timer_delta(m, start, (start + d) % m, &result) == M1_TIMER_OK);
                CHECK(result == d);
            }
        }
    }
    CHECK(m1_timer_delta(M1_TIMER_MODULUS32, UINT32_MAX, 1, &result) == 0 && result == 2);
    CHECK(m1_timer_delta(M1_TIMER_MODULUS32, 1, 0, &result) == 0 && result == UINT32_MAX);
    CHECK(m1_timer_delta(M1_TIMER5_MODULUS, 11999998, 3, &result) == 0 && result == 5);
    CHECK(m1_timer_delta(1, 0, 0, &result) == M1_TIMER_INVALID);
    CHECK(m1_timer_delta(M1_TIMER_MODULUS32 + 1, 0, 0, &result) == M1_TIMER_INVALID);
    CHECK(m1_timer_delta(10, 10, 0, &result) == M1_TIMER_RANGE);
    CHECK(m1_timer_delta(10, 0, 10, &result) == M1_TIMER_RANGE && result == 5);
    CHECK(m1_timer_delta(10, 0, 1, NULL) == M1_TIMER_INVALID);

    CHECK(m1_timer_us_to_ticks(1, 32768, &out) == 0 && out == 1);
    CHECK(m1_timer_ms_to_ticks(1, 32768, &out) == 0 && out == 33);
    CHECK(m1_timer_ticks_to_us(1, 32768, &out) == 0 && out == 30);
    CHECK(m1_timer_ticks_to_ms(32, 32768, &out) == 0 && out == 0);
    CHECK(m1_timer_us_to_ticks(0, UINT32_MAX, &out) == 0 && out == 0);
    CHECK(m1_timer_ms_to_ticks(30000, M1_TIMER5_HZ, &out) == 0 && out == 360000000);
    CHECK(m1_timer_ticks_to_us(UINT64_MAX, UINT32_MAX, &out) == 0 && out == UINT64_C(4294967297000000));
    CHECK(m1_timer_us_to_ticks(UINT64_MAX, 1000000, &out) == 0 && out == UINT64_MAX);
    CHECK(m1_timer_ticks_to_ms(UINT64_MAX, 1000, &out) == 0 && out == UINT64_MAX);
    CHECK(m1_timer_ticks_to_us(UINT64_MAX, 1, &out) == M1_TIMER_OVERFLOW);
    CHECK(m1_timer_ms_to_ticks(UINT64_MAX, 1001, &out) == M1_TIMER_OVERFLOW);
    CHECK(m1_timer_ticks_to_ms(1, 0, &out) == M1_TIMER_INVALID);
    CHECK(m1_timer_us_to_ticks(1, 0, &out) == M1_TIMER_INVALID && out == UINT64_MAX);
    CHECK(m1_timer_us_to_ticks(1, 1, NULL) == M1_TIMER_INVALID);
}

struct stream {
    struct m1_timer_sample data[8];
    unsigned reads, calls, success_at, fail_at;
};

static int next(void *ctx, struct m1_timer_sample *out)
{
    struct stream *s = ctx;
    CHECK(s->reads < 8);
    *out = s->data[s->reads++];
    return s->reads == s->fail_at ? M1_TIMER_IO : M1_TIMER_OK;
}

static int ready(void *ctx)
{
    struct stream *s = ctx;
    return ++s->calls == s->success_at;
}

static void polling(void)
{
    struct stream s = { .data = {{1, 8}, {1, 2}, {1, 6}, {1, 0}, {1, 0}, {1, 1}, {1, 1}, {1, 1}} };
    struct m1_timer_source src = {next, &s, 10, 4, 2};
    struct m1_timer_accumulator acc = {0};
    uint32_t n;
    CHECK(m1_timer_source_wait(&src, ready, &s, 12, 3, &n) == M1_TIMER_TIMEOUT);
    CHECK(s.reads == 4 && s.calls == 3 && n == 3);
    s.reads = s.calls = 0;
    CHECK(m1_timer_source_wait(&src, ready, &s, 0, 7, &n) == M1_TIMER_STALLED);
    CHECK(n == 7 && s.reads == 8);
    s.reads = s.calls = 0;
    CHECK(m1_timer_source_wait(&src, ready, &s, 0, 2, &n) == M1_TIMER_BUDGET && n == 2);
    s.reads = s.calls = 0;
    s.success_at = 2;
    CHECK(m1_timer_source_wait(&src, ready, &s, 5, 2, NULL) == 0 && s.reads == 2);
    s.fail_at = 1;
    s.reads = s.calls = 0;
    CHECK(m1_timer_source_wait(&src, ready, &s, 0, 2, &n) == M1_TIMER_IO && n == 0);
    s.fail_at = 2;
    CHECK(m1_timer_source_wait(&src, ready, &s, 0, 0, &n) == M1_TIMER_INVALID);
    CHECK(m1_timer_source_wait(&src, NULL, &s, 0, 1, &n) == M1_TIMER_INVALID);
    CHECK(s.reads == 1 && s.calls == 0);
    s.reads = 0;
    CHECK(m1_timer_source_wait(&src, ready, &s, 0, 2, &n) == M1_TIMER_IO && n == 1);
    s.reads = s.calls = s.fail_at = s.success_at = 0;
    s.data[1].control = 2;
    CHECK(m1_timer_source_wait(&src, ready, &s, 1, 1, &n) == M1_TIMER_CONTROL);
    s.reads = 0;
    s.data[1].control = 1;
    s.data[1].count = 7;
    CHECK(m1_timer_source_wait(&src, ready, &s, 1, 1, &n) == M1_TIMER_JUMP);
    s.reads = 0;
    s.data[1].count = 10;
    CHECK(m1_timer_source_wait(&src, ready, &s, 1, 1, &n) == M1_TIMER_RANGE);
    s.reads = 0;
    src.max_step = 10;
    CHECK(m1_timer_poll(&src, &acc) == M1_TIMER_INVALID && s.reads == 0);
    src.max_step = 4;
    src.stall_limit = 0;
    CHECK(m1_timer_poll(&src, &acc) == M1_TIMER_INVALID && s.reads == 0);
    src.stall_limit = 2;
    s.data[1].count = 2;
    CHECK(m1_timer_poll(&src, &acc) == 0 && acc.ticks == 0);
    acc.ticks = UINT64_MAX - 4;
    CHECK(m1_timer_poll(&src, &acc) == 0 && acc.ticks == UINT64_MAX);
    CHECK(m1_timer_poll(&src, &acc) == M1_TIMER_OVERFLOW);
    CHECK(acc.ticks == UINT64_MAX && acc.last.count == 2);
}

struct bus {
    uint32_t words[3];
    unsigned reads, fail_at;
};

static int read32(void *ctx, uintptr_t address, uint32_t *value)
{
    struct bus *b = ctx;
    CHECK(b->reads < 3);
    CHECK(address == (b->reads == 1 ? 0x22810054u : 0x22810050u));
    *value = b->words[b->reads++];
    return b->reads == b->fail_at;
}

static void channels(void)
{
    struct bus b = { .words = {0xb71b0010u, 11999999, 0xb71b0010u} };
    struct m1_timer_sample out = {1, 2};
    const struct m1_timer_channel *desc = m1_timer_channel_get(5);
    unsigned i;
    CHECK(desc && desc->hz == 12000000 && desc->modulus == 12000000);
    for (i = 0; i < 256; ++i) {
        if (i == 5) continue;
        CHECK(!m1_timer_channel_get(i));
        CHECK(m1_timer_channel_read(i, read32, &b, &out) == M1_TIMER_UNKNOWN);
    }
    CHECK(m1_timer_channel_read(5, NULL, &b, &out) == M1_TIMER_INVALID);
    CHECK(m1_timer_channel_read(5, read32, &b, NULL) == M1_TIMER_INVALID && !b.reads);
    for (i = 1; i <= 3; ++i) {
        b.reads = 0;
        b.fail_at = i;
        CHECK(m1_timer_channel_read(5, read32, &b, &out) == M1_TIMER_IO && b.reads == i);
    }
    CHECK(out.control == 1 && out.count == 2);
    b.reads = b.fail_at = 0;
    CHECK(m1_timer_channel_read(5, read32, &b, &out) == 0 && b.reads == 3);
    CHECK(out.control == b.words[0] && out.count == b.words[1]);
    b.reads = 0;
    b.words[2] = 0xb71b0050u;
    CHECK(m1_timer_channel_read(5, read32, &b, &out) == M1_TIMER_CONTROL);
    b.reads = 0;
    b.words[0] = b.words[2];
    b.words[1] = 12000000;
    CHECK(m1_timer_channel_read(5, read32, &b, &out) == M1_TIMER_RANGE);
    CHECK(out.control == 0xb71b0010u && out.count == 11999999);
    b.reads = b.words[1] = 0;
    CHECK(m1_timer_channel_read(5, read32, &b, &out) == 0 && out.control == 0xb71b0050u);
    b.reads = b.words[0] = 0;
    CHECK(m1_timer_channel_read(5, read32, &b, &out) == M1_TIMER_CONTROL && b.reads == 1);
}

int main(void)
{
    arithmetic();
    polling();
    channels();
    puts("timer source and channel tests passed");
    return 0;
}
