#ifndef BSP_M1_SD_OWNER_H
#define BSP_M1_SD_OWNER_H

#include "bsp/m1_sd_probe.h"

/*
 * SDK-owned admission boundary for one M1 SD session.
 *
 * This build has no hardware-validated M1 handoff. In particular, the local
 * B6.x work has not established a way to stop every OEM producer, finish the
 * in-flight SD request and its DMA/IRQ effects, and verify restoration.
 * Consequently this backend is deliberately fail-closed: the only production
 * result today is a refusal before any controller register is touched.
 *
 * Unlike the lower-level m1_sd_probe adapter, callers do not supply acquire
 * or restore callbacks here. A future backend must be implemented and tested
 * inside the SDK before state ACTIVE or LOCKED can be produced by these ops.
 */
enum m1_sd_owner_state {
    M1_SD_OWNER_INVALID = 0,
    M1_SD_OWNER_BLOCKED = 1
};

enum m1_sd_owner_reason {
    M1_SD_OWNER_REASON_NONE = 0,
    M1_SD_OWNER_REASON_M1_HANDOFF_UNPROVEN = 1,
    M1_SD_OWNER_REASON_ALREADY_ACTIVE = 2
};

struct m1_sd_owner {
    struct m1_sd_probe adapter;
    enum m1_sd_owner_state state;
    enum m1_sd_owner_reason reason;
    /* Observability only. None of these counters grants ownership. */
    uint32_t acquire_attempts;
    uint32_t refusals;
    uint32_t unexpected_restore_calls;
};

/*
 * Configure the fail-closed M1 backend. claims/source_hz/prepare_budget retain
 * the m1_sd_prepare meanings, but a refusal happens before preflight and no
 * hardware observation is inferred from them. Returns 0 or -1 for bad input.
 */
int m1_sd_owner_init(struct m1_sd_owner *owner, unsigned claims,
    uint32_t source_hz, uint32_t prepare_budget);

/*
 * Recommended one-shot probe entry. Evidence must not overlap any byte of the
 * owner object. The current backend returns SD_PROBE_DENIED,
 * SD_NOT_ACQUIRED, SD_INVALID transport and untouched sector bytes, with zero
 * SD events. This is not a Lab2-C result. The lower-level register-taking
 * APIs remain separate and must not be presented as this admission boundary.
 */
struct sd_probe_report m1_sd_owner_probe_evidence(struct m1_sd_owner *owner,
    uint32_t sectors, uint32_t lba, const uint8_t *reference,
    uint32_t open_budget, uint32_t read_budget,
    struct sd_probe_evidence *evidence);

#endif
