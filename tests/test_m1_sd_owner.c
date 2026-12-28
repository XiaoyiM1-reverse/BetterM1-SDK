#include <stdint.h>
#include "bsp/m1_sd_owner.h"
#include "bsp/m1_sd_config.h"

#define CHECK(x) do { if (!(x)) return __LINE__; } while (0)

static const unsigned required_claims =
    M1_SD_EXCLUSIVE | M1_SD_DMA_STOPPED | M1_SD_IDENT_BUS | M1_SD_DEVICE_MAPPING;

int main(void)
{
    uint8_t reference[512];
    struct m1_sd_owner owner;
    struct sd_probe_evidence evidence;

    for (unsigned i = 0; i < 512; ++i) reference[i] = (uint8_t)(i ^ 0x5au);
    CHECK(m1_sd_owner_init(0, required_claims, 24000000u, 8) < 0);
    CHECK(m1_sd_owner_init(&owner, required_claims, 0, 8) < 0);
    CHECK(owner.state == M1_SD_OWNER_INVALID);
    CHECK(m1_sd_owner_init(&owner, required_claims, 24000000u, 8) == 0);
    CHECK(owner.state == M1_SD_OWNER_BLOCKED);
    CHECK(owner.reason == M1_SD_OWNER_REASON_NONE);
    CHECK(!owner.acquire_attempts && !owner.refusals &&
          !owner.unexpected_restore_calls);

    struct sd_probe_report r = m1_sd_owner_probe_evidence(&owner, 2, 1,
        reference, 17, 4, &evidence);
    CHECK(r.result == SD_PROBE_DENIED);
    CHECK(r.recovery == SD_NOT_ACQUIRED);
    CHECK(r.transport == SD_INVALID);
    CHECK(r.first_diff == 512 && r.differences == 0);
    CHECK(owner.acquire_attempts == 1 && owner.refusals == 1);
    CHECK(owner.reason == M1_SD_OWNER_REASON_M1_HANDOFF_UNPROVEN);
    CHECK(!owner.unexpected_restore_calls);
    CHECK(owner.adapter.probe.state == SD_PROBE_IDLE);
    CHECK(!owner.adapter.controller_io.read && !owner.adapter.controller_io.write);
    CHECK(!evidence.event_count && !evidence.events_dropped);
    CHECK(!sd_probe_passed(&evidence.report) && !sd_probe_passed(&r));
    for (unsigned i = 0; i < 512; ++i) {
        CHECK(!evidence.sector[i]);
        CHECK(evidence.reference[i] == reference[i]);
    }

    /* A refusal is not evidence that the transport worked; a second call is
       another explicit refusal, not a silently repeated hardware attempt. */
    r = m1_sd_owner_probe_evidence(&owner, 2, 1, reference, 17, 4, &evidence);
    CHECK(r.result == SD_PROBE_DENIED && r.recovery == SD_NOT_ACQUIRED);
    CHECK(owner.acquire_attempts == 2 && owner.refusals == 2);
    CHECK(!owner.unexpected_restore_calls);

    /* Ownership/admission is fail-closed for malformed ranges as well. */
    r = m1_sd_owner_probe_evidence(&owner, 1, 1, reference, 17, 4, &evidence);
    CHECK(r.result == SD_PROBE_INVALID && r.recovery == SD_NOT_ACQUIRED);
    CHECK(owner.acquire_attempts == 2 && owner.refusals == 2);
#if defined(__GNUC__)
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wincompatible-pointer-types"
#endif
    r = m1_sd_owner_probe_evidence(&owner, 2, 1, reference, 17, 4,
        (struct sd_probe_evidence *)&owner);
#if defined(__GNUC__)
#pragma GCC diagnostic pop
#endif
    CHECK(r.result == SD_PROBE_INVALID && r.recovery == SD_NOT_ACQUIRED);
    CHECK(owner.state == M1_SD_OWNER_BLOCKED);
    CHECK(owner.acquire_attempts == 2 && owner.refusals == 2);
    CHECK(owner.adapter.probe.acquire != 0 && owner.adapter.probe.restore != 0);
    return 0;
}
