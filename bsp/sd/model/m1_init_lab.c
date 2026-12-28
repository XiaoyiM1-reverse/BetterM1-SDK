/* ARM emulator only. No link into either boot path. */
#ifndef M1_LAB_SIM
#error This fixture requires simulated MMIO and a simulated power-settle barrier
#endif
#include "bsp/m1_sd.h"
#include "bsp/m1_sd_config.h"
#include "bsp/m1_dma.h"
#include "bsp/sdhci.h"

#define REG(addr) (*(volatile uint32_t *)(addr))
#define HOST(off) REG(M1_SD_BASE + (off))
#define IDENT_CLOCK ((M1_SD_DIV_24 << SDH_DIV_SHIFT) | \
                     (M1_SD_TIMEOUT_24_FALLBACK << SDH_TIMEOUT_SHIFT))

static enum m1_sd_gate check_board(unsigned mux)
{
    uint32_t caps = HOST(SDH_CAPS);
    if (!(caps & SDH_CAP_33) || (caps & SDH_TIMEOUT_CAP) ||
        m1_sd_source_hz(caps, REG(M1_SD_SOURCE_REG)) != 24000000u)
        return M1_SD_RATE;
    if ((REG(M1_SD_MUX_REG) & mux) ||
        (REG(M1_SD_GROUP_REG) & M1_SD_GROUP_MASK) != M1_SD_GROUP_MASK)
        return M1_SD_BUS;
    uint32_t dma = REG(M1_SD_DMA_BASE + M1_DMA_STATUS);
    if (dma == UINT32_MAX || !(dma & M1_DMA_AVAILABLE)) return M1_SD_DMA_WAIT;
    uint32_t state = HOST(SDH_PRESENT);
    if ((state & SDH_CARD_STABLE) != SDH_CARD_STABLE) return M1_SD_NO_CARD;
    if (state & SDH_BUSY) return M1_SD_BUSY;
    if (HOST(SDH_STATUS)) return M1_SD_PENDING;
    return M1_SD_PASS;
}

/* Synthetic external barrier: the test harness must acknowledge rail settling. */
int m1_lab_settled(void) __attribute__((noinline,weak));
int m1_lab_settled(void) { return 0; }

enum m1_sd_gate m1_lab_init(struct sd_io *io, unsigned claims, unsigned mux,
                            uint32_t budget, struct m1_sd_diag *diag)
{
    if (!io) return M1_SD_UNCLAIMED;
    io->ctx = 0; io->read = 0; io->write = 0;
    const unsigned need = M1_SD_EXCLUSIVE | M1_SD_DMA_STOPPED | M1_SD_DEVICE_MAPPING;
    if (!diag || (claims & need) != need ||
        (mux != M1_SD_MUX_SPECIAL && mux != M1_SD_MUX_OTHER)) return M1_SD_UNCLAIMED;
    if (budget < 2 + M1_SD_STABLE_SAMPLES) return M1_SD_BUDGET;
    enum m1_sd_gate gate = check_board(mux);
    if (gate) return gate;
    if (HOST(SDH_CLOCK) & SDH_RESET) return M1_SD_RESET_WAIT;
    HOST(SDH_SIGNAL) = 0;
    HOST(SDH_CLOCK) = SDH_RESET_ALL;
    do {
        if (!budget) return M1_SD_RESET_WAIT;
        --budget;
    } while (HOST(SDH_CLOCK) & SDH_RESET);
    gate = check_board(mux);
    if (gate) return gate;
    if (HOST(SDH_HOST2) & SDH_NON_IDENT2) return M1_SD_BUS;
    HOST(SDH_CLOCK) = IDENT_CLOCK | SDH_INTERNAL;
    for (;;) {
        if (!budget) return M1_SD_CLOCK;
        --budget;
        uint32_t c = HOST(SDH_CLOCK);
        if (c & SDH_RESET) return M1_SD_RESET_WAIT;
        if (c == (IDENT_CLOCK | SDH_INTERNAL | SDH_LOCK)) break;
    }
    if (budget < M1_SD_STABLE_SAMPLES) return M1_SD_BUDGET;
    HOST(SDH_HOST) = 0;
    HOST(SDH_HOST) = SDH_POWER_33;
    if (!m1_lab_settled() || (HOST(SDH_HOST) & SDH_POWER_MASK) != SDH_POWER_33)
        return M1_SD_BUS;
    gate = check_board(mux);
    if (gate) return gate;
    HOST(SDH_BLOCK) = 0;
    HOST(SDH_ARG) = 0;
    HOST(SDH_ENABLE) = M1_SD_REQUIRED_EVENTS;
    HOST(SDH_CLOCK) = IDENT_CLOCK | SDH_INTERNAL | 4u;
    return m1_sd_prepare(io, claims | M1_SD_IDENT_BUS, 24000000u, budget, diag);
}
