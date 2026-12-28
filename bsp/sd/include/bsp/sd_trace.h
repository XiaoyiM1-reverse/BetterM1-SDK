#ifndef BSP_SD_TRACE_H
#define BSP_SD_TRACE_H

#include <stdint.h>

/*
 * Optional, allocation-free observation of the polling SD protocol.
 * The log only records; it never changes the command, wait or error policy.
 *
 * Event fields by kind:
 *   OPEN_BEGIN / READ_BEGIN : arg = sector count / LBA, status = budget
 *   WAIT                    : flags = awaited event, cmd/arg = current command,
 *                             response = last raw STATUS, samples = polls used,
 *                             outcome = sd_result (checked before W1C)
 *   COMMAND                 : flags = raw command flags, cmd/arg, response = last
 *                             captured R1/R3/R2, samples = polls used by issue,
 *                             outcome = sd_result
 *   DATA                    : flags = bytes received, cmd = 17, arg = LBA
 *
 * A zero-capacity log counts drops without dereferencing events.  The caller
 * supplies stable storage and serializes access.  Records are observations,
 * not proof that the bus was exclusively owned.
 */
enum sd_trace_kind {
    SD_TRACE_OPEN_BEGIN = 1,
    SD_TRACE_READ_BEGIN = 2,
    SD_TRACE_WAIT = 3,
    SD_TRACE_COMMAND = 4,
    SD_TRACE_DATA = 5,
    SD_TRACE_CSD = 6 /* CMD9; response/status = raw SDHCI RESP1/RESP3 */
};

struct sd_trace_event {
    uint32_t kind;
    uint32_t flags;
    uint32_t cmd;
    uint32_t arg;
    uint32_t response;
    uint32_t status;
    uint32_t samples;
    uint32_t outcome;
};

struct sd_trace_log {
    struct sd_trace_event *events;
    uint32_t capacity;
    uint32_t count;
    uint32_t dropped;
};

/* Clear an existing log, retaining its backing storage and capacity. */
void sd_trace_reset(struct sd_trace_log *log);

#endif
