#ifndef BSP_M1_SD_PROBE_H
#define BSP_M1_SD_PROBE_H

#include "bsp/m1_sd.h"
#include "bsp/sd_probe.h"

/*
 * Adapter configuration is supplied by the startup owner. Claim bits are
 * assertions made by that caller and do not establish ownership themselves.
 * The owner callbacks must be bounded and must implement real acquisition and
 * verified restoration. No default or successful stub is provided.
 */
struct m1_sd_probe {
    struct sd_probe_bus probe;
    struct sd_io controller_io;
    void *owner_ctx;
    int (*owner_acquire)(void *owner_ctx);
    int (*owner_restore)(void *owner_ctx);
    enum m1_sd_gate gate;
    enum sd_restore_result recovery;
    unsigned claims;
    uint32_t source_hz;
    uint32_t prepare_budget;
    struct m1_sd_diag diag;
};

/* Returns 0 when initialized, -1 for invalid configuration. */
int m1_sd_probe_init(struct m1_sd_probe *adapter, void *owner_ctx,
    int (*owner_acquire)(void *owner_ctx),
    int (*owner_restore)(void *owner_ctx), unsigned claims,
    uint32_t source_hz, uint32_t prepare_budget);

#endif
