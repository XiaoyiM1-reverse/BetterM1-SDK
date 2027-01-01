#ifndef M1_OSD_H
#define M1_OSD_H

#include <stdint.h>

enum {
    M1_OSD_WIDTH = 720,
    M1_OSD_HEIGHT = 480,
    M1_OSD_VISIBLE = M1_OSD_WIDTH * M1_OSD_HEIGHT,
    M1_OSD_SLOTS = 4
};

/* Tight INDEX8 observation only. Caller supplies a validated readable mapping;
 * visible bytes, not transfer length or distance to the next allocation. */
static inline int m1_osd_read_index8(const volatile uint8_t *src, uint32_t offset,
                                     uint8_t *out, uint32_t n)
{
    if (!src || !out || !n || offset >= M1_OSD_VISIBLE || n > M1_OSD_VISIBLE - offset)
        return 0;
    for (uint32_t i = 0; i < n; ++i)
        out[i] = src[offset + i];
    return 1;
}

/* Byte i in the little-endian table gives logical layer (i+1)'s slot.
 * Reject disabled, out-of-range and ambiguous routes. */
static inline int m1_osd_slot(uint32_t table, unsigned layer)
{
    if (layer < 1 || layer > M1_OSD_SLOTS)
        return -1;
    unsigned slot = (table >> (8u * (layer - 1u))) & 255u;
    if (slot >= M1_OSD_SLOTS)
        return -1;
    for (unsigned i = 1; i <= M1_OSD_SLOTS; ++i, table >>= 8)
        if (i != layer && (table & 255u) == slot)
            return -1;
    return (int)slot;
}

#endif
