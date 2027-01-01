#ifndef BSP_M1_KEYS_H
#define BSP_M1_KEYS_H
#include <stdint.h>

/* M1 f2 static candidates. Preserve both raw words for board calibration. */
typedef struct { uint32_t in310, in314; } m1_key_sample_t;
enum {
    M1_KEY_HALF = 1u, M1_KEY_FULL = 2u, M1_KEY_PLAY = 4u,
    M1_KEY_Q = 8u, M1_KEY_REC = 16u, M1_KEY_POWER_ON = 32u
};

static inline uint32_t m1_keys_candidates(m1_key_sample_t s)
{
    uint32_t a = ~s.in310, b = ~s.in314;
    return ((b >> 3) & 3u) | ((a & 2u) << 1) | ((a & 1u) << 3)
         | ((a >> 15) & M1_KEY_REC) | ((b & 4u) << 3);
}

/* Zero initialize. Each input must match on two consecutive polls. */
typedef struct { uint32_t previous, stable; int seeded; } m1_keys_filter_t;
static inline uint32_t m1_keys_update(m1_keys_filter_t *f, uint32_t sample)
{
    uint32_t changes = (f->stable ^ sample) & ~(f->previous ^ sample);
    if (!f->seeded) {
        f->seeded = 1;
        f->stable = sample;
        changes = 0;
    }
    f->previous = sample;
    f->stable ^= changes;
    return changes;
}

/* Input bit 1 = line 55b, bit 0 = line 55a. Direction in firmware units.
 * Return 0 on a repeated sample or a missed (two-bit) transition. */
static inline int m1_dial_delta(unsigned prev, unsigned next)
{
    unsigned edges = prev ^ next;
    if (prev > 3 || next > 3 || (edges != 1 && edges != 2)) return 0;
    return ((next == 0 || next == 3) == (edges == 2)) ? 1 : -1;
}
#endif
