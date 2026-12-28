#include "bsp/m1_sd.h"
#include "bsp/m1_dma.h"
#include "bsp/m1_mmio.h"
#include "bsp/m1_sd_config.h"
#include "bsp/sdhci.h"

#ifndef M1_SD_MMIO_READ32
#define M1_SD_MMIO_READ32 m1_mmio_read32
#endif
#ifndef M1_SD_MMIO_WRITE32
#define M1_SD_MMIO_WRITE32 m1_mmio_write32
#endif

uint32_t m1_sd_source_hz(uint32_t caps, uint32_t selector)
{
    uint32_t mhz;
    switch (selector & M1_SD_SOURCE_MASK) {
    case M1_SD_SRC_200: mhz = 200; break;
    case M1_SD_SRC_100: mhz = 100; break;
    case M1_SD_SRC_50: mhz = 50; break;
    case M1_SD_SRC_24: mhz = 24; break;
    default: return 0;
    }
    uint32_t advertised = (caps & SDH_BASE_MHZ_MASK) >> SDH_BASE_MHZ_SHIFT;
    if (advertised && advertised != mhz) return 0;
    return mhz * 1000000u;
}

static uint32_t reg_read(void *base, uint32_t offset)
{
    return M1_SD_MMIO_READ32(base, offset);
}

static void reg_write(void *base, uint32_t offset, uint32_t value)
{
    M1_SD_MMIO_WRITE32(base, offset, value);
}

static int claimed(struct sd_io *io, unsigned claims)
{
    const unsigned required = M1_SD_EXCLUSIVE | M1_SD_DMA_STOPPED |
                              M1_SD_IDENT_BUS | M1_SD_DEVICE_MAPPING;
    if (!io) return 0;
    io->ctx = 0;
    io->read = 0;
    io->write = 0;
    return (claims & required) == required;
}

static enum m1_sd_gate check_pair(struct m1_sd_diag *d)
{
    d->dma = reg_read((void *)M1_SD_DMA_BASE, M1_DMA_STATUS);
    d->clock = reg_read((void *)M1_SD_BASE, SDH_CLOCK);
    if (!m1_dma1_available(d->dma)) return M1_SD_DMA_WAIT;
    if (d->clock & SDH_RESET) return M1_SD_RESET_WAIT;
    if ((d->clock & SDH_CLOCK_ON) != SDH_CLOCK_ON) return M1_SD_CLOCK;
    if ((d->clock & SDH_DIV_MASK) != (d->expected_div << SDH_DIV_SHIFT)) return M1_SD_RATE;
    return M1_SD_PASS;
}

static enum m1_sd_gate bind_checked(struct sd_io *io, struct m1_sd_diag *plan)
{
    void *base = (void *)M1_SD_BASE;

    /* Two observations detect a changing host but do not establish ownership. */
    for (unsigned i = 0; i < M1_SD_STABLE_SAMPLES; ++i) {
        uint32_t state = reg_read(base, SDH_PRESENT);
        if ((state & SDH_CARD_STABLE) != SDH_CARD_STABLE) return M1_SD_NO_CARD;
        if (state & SDH_BUSY) return M1_SD_BUSY;
        if (plan) {
            enum m1_sd_gate gate = check_pair(plan);
            if (gate != M1_SD_PASS) return gate;
        } else if ((reg_read(base, SDH_CLOCK) & (SDH_RESET | SDH_CLOCK_ON)) != SDH_CLOCK_ON)
            return M1_SD_CLOCK;
        if ((reg_read(base, SDH_HOST) & SDH_NON_IDENT) ||
            (reg_read(base, SDH_HOST2) & SDH_NON_IDENT2))
            return M1_SD_BUS;
        if (reg_read(base, SDH_SIGNAL)) return M1_SD_SIGNALS;
        if ((reg_read(base, SDH_ENABLE) & M1_SD_REQUIRED_EVENTS) != M1_SD_REQUIRED_EVENTS)
            return M1_SD_MASKED;
        if (reg_read(base, SDH_STATUS)) return M1_SD_PENDING;
    }
    io->ctx = base;
    io->read = reg_read;
    io->write = reg_write;
    return M1_SD_PASS;
}

enum m1_sd_gate m1_sd_bind(struct sd_io *io, unsigned claims)
{
    if (!claimed(io, claims)) return M1_SD_UNCLAIMED;
    return bind_checked(io, 0);
}

enum m1_sd_gate m1_sd_prepare(struct sd_io *io, unsigned claims, uint32_t source_hz,
                              uint32_t budget, struct m1_sd_diag *d)
{
    int allowed = claimed(io, claims);
    if (!d) return M1_SD_UNCLAIMED;
    d->samples = d->dma = d->clock = d->expected_div = 0;
    d->planned_hz = source_hz;
    if (!allowed) return M1_SD_UNCLAIMED;
    /* Match the observed power-of-two encoding; never silently saturate. */
    for (unsigned shift = 1; shift <= SDH_MAX_SHIFT && d->planned_hz > M1_SD_IDENT_HZ; ++shift) {
        d->expected_div = 1u << (shift - 1);
        d->planned_hz = (d->planned_hz >> 1) + (d->planned_hz & 1);
    }
    if (d->planned_hz < M1_SD_MIN_HZ || d->planned_hz > M1_SD_IDENT_HZ) return M1_SD_RATE;
    enum m1_sd_gate reason = M1_SD_BUDGET;
    unsigned stable = 0;
    while (d->samples < budget) {
        ++d->samples;
        reason = check_pair(d);
        if (reason == M1_SD_RATE) return reason;
        if (reason == M1_SD_PASS) {
            if (++stable == M1_SD_STABLE_SAMPLES) return bind_checked(io, d);
            reason = M1_SD_BUDGET;
            continue;
        }
        stable = 0;
    }
    return reason;
}
