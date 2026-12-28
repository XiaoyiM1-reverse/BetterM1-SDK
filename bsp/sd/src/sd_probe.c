#include "bsp/sd_probe.h"

static int overlaps(const void *a, uint32_t a_size, const void *b, uint32_t b_size)
{
    uintptr_t start_a = (uintptr_t)a;
    uintptr_t start_b = (uintptr_t)b;
    return start_a < start_b + b_size && start_b < start_a + a_size;
}

int sd_probe_passed(const struct sd_probe_report *report)
{
    return report && report->result == SD_PROBE_MATCH && report->recovery == SD_RESTORED;
}

static struct sd_probe_report probe_run(struct sd_probe_bus *bus, uint32_t sectors,
    uint32_t lba, const uint8_t *reference, uint32_t open_budget, uint32_t read_budget,
    uint8_t sector[512], struct sd_trace_log *trace)
{
    struct sd_probe_report r = {SD_PROBE_INVALID, SD_NOT_ACQUIRED, SD_INVALID, 512, 0};
    struct sd_card card;
    if (!bus || !bus->io.read || !bus->io.write || !bus->acquire || !bus->restore ||
        /* Eight commands need idle + complete, and CMD7 also needs transfer. */
        !reference || lba >= sectors || open_budget < 17 || read_budget < 4) return r;

    r.result = SD_PROBE_DENIED;
    if (bus->state != SD_PROBE_IDLE) {
        r.recovery = SD_OWNERSHIP_UNKNOWN;
        return r;
    }
    bus->state = SD_PROBE_BUSY;
    int grant = bus->acquire(bus->io.ctx);
    if (grant) {
        if (grant < 0) r.recovery = SD_OWNERSHIP_UNKNOWN;
        bus->state = grant > 0 ? SD_PROBE_IDLE : SD_PROBE_LOCKED;
        return r;
    }

    r.result = SD_PROBE_OPEN_FAILED;
    r.transport = sd_open_hc_traced(&card, &bus->io, sectors, open_budget, trace);
    if (r.transport == SD_OK) {
        r.result = SD_PROBE_READ_FAILED;
        r.transport = sd_read_sector_traced(&card, lba, sector, read_budget, trace);
    }
    /* Return the bus before doing any comparison. Never consume a partial read. */
    int failed = bus->restore(bus->io.ctx);
    r.recovery = failed ? SD_RESTORE_FAILED : SD_RESTORED;
    bus->state = failed ? SD_PROBE_LOCKED : SD_PROBE_IDLE;
    if (r.transport != SD_OK) return r;

    for (unsigned i = 0; i < 512; ++i) {
        if (sector[i] != reference[i]) {
            if (!r.differences) r.first_diff = i;
            ++r.differences;
        }
    }
    r.result = r.differences ? SD_PROBE_MISMATCH : SD_PROBE_MATCH;
    return r;
}

struct sd_probe_report sd_probe_sector(struct sd_probe_bus *bus, uint32_t sectors,
    uint32_t lba, const uint8_t *reference, uint32_t open_budget, uint32_t read_budget)
{
    uint8_t sector[512];
    return probe_run(bus, sectors, lba, reference, open_budget, read_budget, sector, 0);
}

struct sd_probe_report sd_probe_sector_evidence(struct sd_probe_bus *bus, uint32_t sectors,
    uint32_t lba, const uint8_t *reference, uint32_t open_budget, uint32_t read_budget,
    struct sd_probe_evidence *evidence)
{
    const struct sd_probe_report invalid = {SD_PROBE_INVALID, SD_NOT_ACQUIRED, SD_INVALID, 512, 0};
    if (!evidence) return invalid;
    /* Do not erase a bus or a reference block through an alias.  There is no
       safe partial initialization of the evidence object in that case. */
    if ((bus && overlaps(evidence, sizeof *evidence, bus, sizeof *bus)) ||
        (reference && overlaps(evidence, sizeof *evidence, reference, 512)))
        return invalid;
    evidence->report = invalid;
    for (uint32_t i = 0; i < 512; ++i) {
        evidence->sector[i] = 0;
        evidence->reference[i] = reference ? reference[i] : 0;
    }
    evidence->event_count = 0;
    evidence->events_dropped = 0;
    struct sd_trace_log trace = {
        evidence->events, SD_PROBE_EVIDENCE_EVENTS, 0, 0
    };
    evidence->report = probe_run(bus, sectors, lba, reference, open_budget, read_budget,
                                 evidence->sector, &trace);
    evidence->event_count = trace.count;
    evidence->events_dropped = trace.dropped;
    return evidence->report;
}
