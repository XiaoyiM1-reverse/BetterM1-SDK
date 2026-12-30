#include <services/health.h>
#include <stdio.h>

#define CHECK(expr) do { if (!(expr)) { puts(#expr); return 1; } } while (0)

int main(void)
{
    bm_health_t h = {0};
    CHECK(!bm_health_sample(NULL, 0, 0, false));
    BM_HEALTH_SAMPLE(&h, UINT32_MAX - 2, 1, true);
    CHECK(h.samples == 1 && !h.elapsed_ticks && !h.wraps);
    CHECK(bm_health_sample(&h, 2, 2, false));
    CHECK(h.wraps == 1 && h.busy_ticks == 5 && h.elapsed_ticks == 5);
    CHECK(bm_health_sample(&h, 7, 3, true));
    CHECK(h.max_gap_ticks == 5 && h.max_from_id == 1 && h.max_to_id == 2);
    CHECK(h.elapsed_ticks == 10 && h.busy_ticks == 5);
    CHECK(bm_health_sample(&h, 6, 4, false));
    CHECK(h.max_gap_ticks == UINT32_MAX && h.max_from_id == 3 && h.max_to_id == 4);
    CHECK(h.elapsed_ticks == UINT64_C(4294967305) && h.busy_ticks == UINT64_C(4294967300));
    CHECK(h.wraps == 2 && h.samples == 4);
    h.samples = UINT32_MAX;
    CHECK(!bm_health_sample(&h, 1, 5, true));
    CHECK(h.last_id == 4 && h.wraps == 2 && h.samples == UINT32_MAX);

    bm_health_t z = {0};
    BM_HEALTH_SAMPLE(&z, 0, 8, false);
    BM_HEALTH_SAMPLE(&z, 0, 9, true);
    CHECK(!z.max_gap_ticks && z.max_from_id == 8 && z.max_to_id == 9);
    unsigned char a[] = {0, 7, 7, 7, 7, 0};
    CHECK(!bm_health_stack(NULL, a, 4, 7));
    CHECK(!bm_health_stack(&z, NULL, 4, 7));
    CHECK(!bm_health_stack(&z, a, 0, 7));
    CHECK(!z.stack_bytes);
    BM_HEALTH_STACK(&z, a + 1, 4, 7);
    CHECK(z.stack_bytes == 4 && !z.peak_used_bytes);
    CHECK(!bm_health_stack(&z, a, 5, 7));
    CHECK(z.stack_bytes == 4 && !z.peak_used_bytes);
    a[2] = 1;
    CHECK(bm_health_stack(&z, a + 1, 4, 7) && z.peak_used_bytes == 3);
    a[2] = 7;
    CHECK(bm_health_stack(&z, a + 1, 4, 7) && z.peak_used_bytes == 3);
    a[1] = 1;
    CHECK(bm_health_stack(&z, a + 1, 4, 7) && z.peak_used_bytes == 4);
    CHECK(a[0] == 0 && a[5] == 0 && a[1] == 1 && z.samples == 2);
    return 0;
}
