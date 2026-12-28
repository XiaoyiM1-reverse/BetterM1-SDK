#include <bsp/m1_memory.h>

/* Also run freestanding: the return value identifies the first failing line. */
#define CHECK(expr) do { if (!(expr)) return __LINE__; } while (0)

int main(void)
{
    static const uint32_t bases[] = { 0, 0x40000000u, 0xc0000000u };
    static const uint32_t holes[] = {
        0x10000000u, 0x3fffffffu, 0x60000000u, 0x80000000u,
        0xbfffffffu, 0xe0000000u, UINT32_MAX
    };
    uint32_t p = 42;
    CHECK(!m1_mem_normalize(0, 1, 0));
    CHECK(!m1_mem_cached(0, 1, 0));
    CHECK(!m1_mem_uncached(0, 1, 0));
    CHECK(!m1_mem_normalize(0, 0, &p));
    for (unsigned i = 0; i < sizeof holes / sizeof holes[0]; ++i) {
        CHECK(!m1_mem_cached(holes[i], 1, &p));
        CHECK(!m1_mem_uncached(holes[i], UINT32_MAX, &p));
        CHECK(m1_mem_region(holes[i], 1) == M1_MEM_INVALID);
    }
    CHECK(p == 42);
    _Static_assert(M1_MEM_PLUS_SIZE == 1036288u, "PLUS size");
    for (unsigned i = 0; i < 3; ++i) {
        uint32_t base = bases[i];
        uint32_t span = i == 0 ? 0x10000000u : 0x20000000u;
        CHECK(m1_mem_normalize(base, span, &p) && p == 0);
        CHECK(m1_mem_normalize(base + span - 1, 1, &p) && p == span - 1);
        CHECK(!m1_mem_normalize(base + span - 1, 2, &p));
        CHECK(!m1_mem_normalize(base + 1, UINT32_MAX, &p));
        uint32_t a = base + 0x015da000u;
        CHECK(m1_mem_cached(a, 32, &p) && p == 0xc15da000u);
        CHECK(m1_mem_uncached(a, 32, &p) && p == 0x415da000u);
        CHECK(m1_mem_region(a - 0x2460, 0x460) == M1_MEM_HEAP_HEAD);
        CHECK(m1_mem_region(a - 0x2000, 0x2000) == M1_MEM_SAFE);
        CHECK(m1_mem_region(a - 1, 2) == M1_MEM_MIXED);
        CHECK(m1_mem_in_plus(a, 0xfd000));
        CHECK(!m1_mem_in_plus(a, 0xfd001));
        CHECK(m1_mem_region(a + 0xfd000, 0xba0) == M1_MEM_HEAP_TAIL);
        CHECK(m1_mem_region(base + 0x016d7ba0, 0x13a500) == M1_MEM_RTOS);
        CHECK(m1_mem_region(base + 0x018120a0, 1) == M1_MEM_OTHER);
        CHECK(m1_mem_region(base, span) == M1_MEM_MIXED);
        for (unsigned j = 0; j < 3; ++j) {
            uint32_t b = bases[j] + 0x015da000u;
            CHECK(m1_mem_overlaps(a, 32, b + 31, 1));
            CHECK(!m1_mem_overlaps(a, 32, b + 32, 1));
            CHECK(!m1_mem_overlaps(b + 32, 1, a, 32));
            CHECK(m1_mem_overlaps(a, 0, b + 32, 1));
            CHECK(m1_mem_overlaps(a, 1, b + 32, UINT32_MAX));
            CHECK(m1_mem_owned(a, 32, b, 32));
            CHECK(m1_mem_owned(a + 31, 1, b, 32));
            CHECK(!m1_mem_owned(a + 31, 2, b, 32));
            CHECK(!m1_mem_owned(a, 1, b + 1, 32));
            CHECK(!m1_mem_owned(a, 1, b - 1, 32));
            CHECK(!m1_mem_owned(a, 1, b, 0xfd001));
            CHECK(!m1_mem_owned(a, 1, b, 0));
            CHECK(!m1_mem_owned(a, 0, b, 32));
            CHECK(!m1_mem_owned(a, UINT32_MAX, b, 32));
        }
    }
    CHECK(m1_mem_cached(0x5d203c00u, 1, &p) && p == 0xdd203c00u);
    CHECK(!m1_mem_owned(0x5d203c00u, 1, p, 32));
    CHECK(m1_mem_overlaps(0x5d203c00u, 1, p, 32));
    CHECK(!m1_mem_overlaps(0x5d203c00u, 1, 0x0d203c00u, 32));
    return 0;
}
