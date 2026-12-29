#ifndef BSP_M1_TIMER_CHANNEL_H
#define BSP_M1_TIMER_CHANNEL_H

#include "bsp/m1_timer_source.h"

/* Inherited 3.2-f2 profile only. Nominal rate, not a calibrated clock. */
#define M1_TIMER5_HZ UINT32_C(12000000)
#define M1_TIMER5_MODULUS UINT32_C(12000000)

struct m1_timer_channel {
    uintptr_t control_address, count_address;
    uint32_t hz;
    uint64_t modulus;
};

/* Return zero after one successful read, nonzero on bus/backend error. */
typedef int (*m1_timer_read32_fn)(void *ctx, uintptr_t address, uint32_t *value);

/* NULL for every unknown channel; never infer addresses by stride. */
const struct m1_timer_channel *m1_timer_channel_get(unsigned channel);

/* Read control/count/control through an injected backend only. Publish the
 * sample only for an unchanged, recognized control and an in-range count. */
int m1_timer_channel_read(unsigned channel, m1_timer_read32_fn read32,
                          void *ctx, struct m1_timer_sample *out);

#endif
