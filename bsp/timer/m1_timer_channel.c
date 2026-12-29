#include "bsp/m1_timer_channel.h"

static const struct m1_timer_channel timer5 = {
    UINT32_C(0x22810050), UINT32_C(0x22810054), M1_TIMER5_HZ, M1_TIMER5_MODULUS
};

const struct m1_timer_channel *m1_timer_channel_get(unsigned channel)
{
    return channel == 5u ? &timer5 : 0;
}

int m1_timer_channel_read(unsigned channel, m1_timer_read32_fn read32,
                          void *ctx, struct m1_timer_sample *out)
{
    const struct m1_timer_channel *desc = m1_timer_channel_get(channel);
    uint32_t before, count, after;
    if (!desc) return M1_TIMER_UNKNOWN;
    if (!read32 || !out) return M1_TIMER_INVALID;
    if (read32(ctx, desc->control_address, &before)) return M1_TIMER_IO;
    if (before != UINT32_C(0xb71b0010) && before != UINT32_C(0xb71b0050))
        return M1_TIMER_CONTROL;
    if (read32(ctx, desc->count_address, &count) ||
        read32(ctx, desc->control_address, &after)) return M1_TIMER_IO;
    if (before != after) return M1_TIMER_CONTROL;
    if (count >= desc->modulus) return M1_TIMER_RANGE;
    out->control = before;
    out->count = count;
    return M1_TIMER_OK;
}
