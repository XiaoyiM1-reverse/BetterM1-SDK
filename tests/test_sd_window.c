#include "sd_window.h"
#define CHECK(x) do { if (!(x)) return __LINE__; } while (0)

int main(void)
{
    struct sd_snapshot s = {0x19003208, 0x60, 0x100401, 0, 0, 0, 0, 0x19003208};
    struct sd_observation o;
    CHECK(sd_observe(&s, &o) == WINDOW_OUTSIDE);
    s.last |= 3;
    CHECK(sd_observe(&s, &o) == WINDOW_CHANGED);
    s.first = s.last;
    CHECK(sd_observe(&s, &o) == WINDOW_ZERO);
    s.host = 0xf07; s.clock = 0xc0007; s.caps = 0x27e63299;
    s.present = 0x01ff0206; s.dma = 0x100400;
    CHECK(sd_observe(&s, &o) == WINDOW_VISIBLE);
    CHECK(o.read_active && !o.dma_available && o.width == 4 && o.high_speed);
    CHECK(o.estimated_hz == 50000000);
    s.dma |= 1;
    CHECK(sd_observe(&s, &o) == WINDOW_VISIBLE && o.read_active && o.dma_available);
    s.present = 0x01ff0000;
    CHECK(sd_observe(&s, &o) == WINDOW_VISIBLE && !o.read_active && o.dma_available);
    s.clock = 0x8007;
    CHECK(sd_observe(&s, &o) == WINDOW_VISIBLE && o.estimated_hz == 195312);
    s.src = 0xf0;
    CHECK(sd_observe(&s, &o) == WINDOW_VISIBLE && !o.estimated_hz);
    s.src = 0x60;
    const uint32_t invalid[] = {5, 0x1000007, 0x27, 0x47, 0x87};
    for (unsigned i = 0; i < sizeof invalid / sizeof *invalid; ++i) {
        s.clock = invalid[i];
        CHECK(sd_observe(&s, &o) == WINDOW_VISIBLE && !o.estimated_hz);
    }
    s.clock = 7; s.last ^= 8;
    CHECK(sd_observe(&s, &o) == WINDOW_CHANGED && !o.width && !o.dma_available);
    for (unsigned i = 0; i < 3; ++i) {
        s.first = s.last = i;
        CHECK(sd_observe(&s, &o) == WINDOW_UNKNOWN);
    }
    s.first = s.last = 3; s.present = UINT32_MAX;
    CHECK(sd_observe(&s, &o) == WINDOW_UNKNOWN);
    CHECK(sd_observe(0, &o) == WINDOW_UNKNOWN && sd_observe(&s, 0) == WINDOW_UNKNOWN);
    return 0;
}
