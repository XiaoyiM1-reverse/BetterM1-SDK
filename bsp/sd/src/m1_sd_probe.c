#include "bsp/m1_sd_probe.h"
#include "bsp/m1_sd_config.h"
#include "bsp/sdhci.h"

static uint32_t adapter_read(void *ctx, uint32_t offset)
{
    struct m1_sd_probe *a = ctx;
    if (!a->controller_io.read) return UINT32_MAX;
    return a->controller_io.read(a->controller_io.ctx, offset);
}

static void adapter_write(void *ctx, uint32_t offset, uint32_t value)
{
    struct m1_sd_probe *a = ctx;
    if (a->controller_io.write)
        a->controller_io.write(a->controller_io.ctx, offset, value);
}

static int adapter_restore(void *ctx)
{
    struct m1_sd_probe *a = ctx;
    a->controller_io = (struct sd_io){0};
    int rc = a->owner_restore(a->owner_ctx);
    a->recovery = rc ? SD_RESTORE_FAILED : SD_RESTORED;
    return rc;
}

static int adapter_acquire(void *ctx)
{
    struct m1_sd_probe *a = ctx;
    a->gate = M1_SD_UNCLAIMED;
    a->diag = (struct m1_sd_diag){0};
    a->controller_io = (struct sd_io){0};
    a->recovery = SD_NOT_ACQUIRED;
    int grant = a->owner_acquire(a->owner_ctx);
    if (grant > 0) a->recovery = SD_NOT_ACQUIRED;
    if (grant < 0) a->recovery = SD_OWNERSHIP_UNKNOWN;
    if (grant) return grant;
    a->gate = m1_sd_prepare(&a->controller_io, a->claims, a->source_hz,
                            a->prepare_budget, &a->diag);
    if (a->gate == M1_SD_PASS) return 0;
    /* A grant followed by failed preflight must be rolled back here. */
    return adapter_restore(a) ? -1 : 1;
}

int m1_sd_probe_init(struct m1_sd_probe *a, void *owner_ctx,
    int (*owner_acquire)(void *), int (*owner_restore)(void *), unsigned claims,
    uint32_t source_hz, uint32_t prepare_budget)
{
    const unsigned required = M1_SD_EXCLUSIVE | M1_SD_DMA_STOPPED |
                              M1_SD_IDENT_BUS | M1_SD_DEVICE_MAPPING;
    if (!a || !owner_acquire || !owner_restore || (claims & required) != required ||
        !source_hz || prepare_budget < M1_SD_STABLE_SAMPLES) return -1;
    a->owner_ctx = owner_ctx;
    a->owner_acquire = owner_acquire;
    a->owner_restore = owner_restore;
    a->claims = claims;
    a->source_hz = source_hz;
    a->prepare_budget = prepare_budget;
    a->gate = M1_SD_UNCLAIMED;
    a->diag = (struct m1_sd_diag){0};
    a->controller_io = (struct sd_io){0};
    a->recovery = SD_NOT_ACQUIRED;
    a->probe.state = SD_PROBE_IDLE;
    a->probe.io = (struct sd_io){a, adapter_read, adapter_write};
    a->probe.acquire = adapter_acquire;
    a->probe.restore = adapter_restore;
    return 0;
}
