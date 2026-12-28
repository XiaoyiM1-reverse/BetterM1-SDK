#include "bsp/m1_sd_owner.h"
#include "bsp/m1_sd_config.h"

static int owner_overlaps(const void *a, uint32_t a_size,
                          const void *b, uint32_t b_size)
{
    uintptr_t start_a = (uintptr_t)a;
    uintptr_t start_b = (uintptr_t)b;
    return start_a < start_b + b_size && start_b < start_a + a_size;
}

static int owner_acquire(void *ctx)
{
    struct m1_sd_owner *owner = ctx;
    owner->acquire_attempts++;
    owner->reason = M1_SD_OWNER_REASON_M1_HANDOFF_UNPROVEN;
    owner->refusals++;
    /* Positive: explicitly refused, unchanged. No controller was configured. */
    return 1;
}

static int owner_restore(void *ctx)
{
    struct m1_sd_owner *owner = ctx;
    owner->unexpected_restore_calls++;
    /* No production path reaches this today; a future handoff must replace it. */
    return 1;
}

int m1_sd_owner_init(struct m1_sd_owner *owner, unsigned claims,
                     uint32_t source_hz, uint32_t prepare_budget)
{
    if (!owner) return -1;
    *owner = (struct m1_sd_owner){0};
    if (m1_sd_probe_init(&owner->adapter, owner, owner_acquire, owner_restore,
                         claims, source_hz, prepare_budget) != 0)
        return -1;
    owner->state = M1_SD_OWNER_BLOCKED;
    owner->reason = M1_SD_OWNER_REASON_NONE;
    return 0;
}

struct sd_probe_report m1_sd_owner_probe_evidence(struct m1_sd_owner *owner,
    uint32_t sectors, uint32_t lba, const uint8_t *reference,
    uint32_t open_budget, uint32_t read_budget,
    struct sd_probe_evidence *evidence)
{
    const struct sd_probe_report invalid = {
        SD_PROBE_INVALID, SD_NOT_ACQUIRED, SD_INVALID, 512, 0
    };
    if (!owner || !evidence || owner->state != M1_SD_OWNER_BLOCKED ||
        owner_overlaps(evidence, sizeof *evidence, owner, sizeof *owner))
        return invalid;
    return sd_probe_sector_evidence(&owner->adapter.probe, sectors, lba,
        reference, open_budget, read_budget, evidence);
}
