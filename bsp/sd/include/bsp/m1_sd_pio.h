#ifndef BSP_M1_SD_PIO_H
#define BSP_M1_SD_PIO_H
#include "sd_poll.h"
#include "sdhci.h"

/* Initialized M1 host only. Caller owns the port, gate, dispatch and DMA
 * exclusion. Never reset the card or clear pending events in these helpers. */
#define M1_PIO_READ_EVENTS  0x007f0023u
#define M1_PIO_RW_EVENTS    (M1_PIO_READ_EVENTS | 0x10u)
#define M1_PIO_OUTPUT       4u

/* Snapshot SIGNAL and ENABLE before calling. On any result restore them
 * after quiescence, SIGNAL last. Bit 15 is not a required event source. */
static inline void m1_pio_arm(const struct sd_io *io, uint32_t enable, uint32_t required)
{
    io->write(io->ctx, SDH_SIGNAL, 0);
    io->write(io->ctx, SDH_ENABLE, enable | required);
}

/* Caller verifies board-specific divider, power, idle lines and ownership.
 * A changed clock still needs settling and readback before issuing CMD. */
static inline int m1_pio_start_clock(const struct sd_io *io, uint32_t saved)
{
    if ((saved & (SDH_RESET | SDH_INTERNAL | SDH_LOCK)) != (SDH_INTERNAL | SDH_LOCK)
        || io->read(io->ctx, SDH_CLOCK) != saved) return SD_HOST;
    if (!(saved & M1_PIO_OUTPUT)) io->write(io->ctx, SDH_CLOCK, saved | M1_PIO_OUTPUT);
    return SD_OK;
}

/* Only after confirmed idle. Never overwrite an unexpected configuration. */
static inline int m1_pio_restore_clock(const struct sd_io *io, uint32_t saved)
{
    uint32_t now = io->read(io->ctx, SDH_CLOCK);
    if (now == saved) return SD_OK;
    if (saved & SDH_RESET || now != (saved | M1_PIO_OUTPUT)) return SD_HOST;
    io->write(io->ctx, SDH_CLOCK, saved);
    return io->read(io->ctx, SDH_CLOCK) == saved ? SD_OK : SD_HOST;
}
#endif
