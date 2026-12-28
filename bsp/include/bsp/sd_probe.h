#ifndef BSP_SD_PROBE_H
#define BSP_SD_PROBE_H
#include "bsp/sd_poll.h"
#include "bsp/sd_trace.h"

enum sd_probe_state { SD_PROBE_IDLE, SD_PROBE_BUSY, SD_PROBE_LOCKED };
enum sd_probe_result {
    SD_PROBE_INVALID, SD_PROBE_DENIED, SD_PROBE_OPEN_FAILED,
    SD_PROBE_READ_FAILED, SD_PROBE_MISMATCH, SD_PROBE_MATCH
};
enum sd_restore_result { SD_NOT_ACQUIRED, SD_RESTORED, SD_RESTORE_FAILED, SD_OWNERSHIP_UNKNOWN };

/* One persistent instance per controller; caller serializes all access.
 * acquire: 0 = exclusive 1-bit identification bus, >0 = denied, unchanged,
 * <0 = ownership uncertain (lock out). restore: 0 only after verified recovery.
 * Both callbacks must be bounded. Neither may infer ownership from inactivity. */
struct sd_probe_bus {
    enum sd_probe_state state;
    struct sd_io io;
    int (*acquire)(void *ctx);
    int (*restore)(void *ctx);
};
struct sd_probe_report {
    enum sd_probe_result result;
    enum sd_restore_result recovery;
    int transport; /* SD_INVALID if no transport attempted */
    uint32_t first_diff; /* 0..511 for mismatch; 512 otherwise */
    uint32_t differences;
};
/* Passing requires BOTH SD_PROBE_MATCH and SD_RESTORED. NULL fails. */
int sd_probe_passed(const struct sd_probe_report *report);
/* reference is an independent, immutable 512-byte sector in RAM.
 * Minimum open/read status samples: 17/4. Delays and retries need more. */
struct sd_probe_report sd_probe_sector(struct sd_probe_bus *bus, uint32_t sectors,
    uint32_t lba, const uint8_t *reference, uint32_t open_budget, uint32_t read_budget);

#define SD_PROBE_EVIDENCE_EVENTS 64u

/*
 * Bounded, pointer-free evidence payload for one probe.  The caller owns this
 * object and must not overlap it with the reference block or a bus object.
 * Copying this object is meaningful; unlike sd_trace_log it contains no
 * self-pointer.  Trace records can be dropped when full (events_dropped counts
 * them); the raw 512-byte sector and the report are never dropped.
 */
struct sd_probe_evidence {
    struct sd_probe_report report;
    uint8_t sector[512];
    uint8_t reference[512];
    struct sd_trace_event events[SD_PROBE_EVIDENCE_EVENTS];
    uint32_t event_count;
    uint32_t events_dropped;
};

/*
 * Same acquisition, restore and comparison semantics as sd_probe_sector, with
 * the complete raw buffer, an independent copy of the reference, and a bounded
 * trace retained in evidence.  evidence is required.  The artifact is filled
 * even when restoration fails or the transport rejects its final bytes.
 * Comparison still occurs only when transport == SD_OK.  Passing still requires
 * sd_probe_passed(&evidence->report).
 */
struct sd_probe_report sd_probe_sector_evidence(struct sd_probe_bus *bus, uint32_t sectors,
    uint32_t lba, const uint8_t *reference, uint32_t open_budget, uint32_t read_budget,
    struct sd_probe_evidence *evidence);
#endif
