#ifndef BSP_SD_POLL_H
#define BSP_SD_POLL_H
#include <stdint.h>

struct sd_trace_log;

enum sd_result { SD_OK, SD_INVALID, SD_TIMEOUT, SD_CRC, SD_HOST, SD_CARD, SD_RANGE };
/* Aligned 32-bit register transactions, offsets relative to the host. */
struct sd_io {
    void *ctx;
    uint32_t (*read)(void *, uint32_t);
    void (*write)(void *, uint32_t, uint32_t);
};
struct sd_card {
    const struct sd_io *io;
    uint32_t sectors; /* trusted caller limit, not discovered capacity */
    uint32_t rca;
};
/* Requires exclusive, preconfigured 1-bit identification bus. Budget counts
 * status samples across the whole operation, not milliseconds. */
int sd_open_hc(struct sd_card *card, const struct sd_io *io, uint32_t sectors, uint32_t budget);
/* dst must have 512 bytes; discard on error. Reinitialize after transport errors. */
int sd_read_sector(struct sd_card *card, uint32_t lba, uint8_t *dst, uint32_t budget);
/* Single 512-byte PIO write. Caller must own the host and authorize this LBA.
 * Requires Buffer Write Ready status enabled. On failure after launch the
 * target block is indeterminate; do not retry. SD_OK includes CMD13 ready/TRAN. */
int sd_write_sector(struct sd_card *card, uint32_t lba, const uint8_t *src, uint32_t budget);

/* Same operations and budgets, with an optional observation log.  A NULL log
 * is identical to the original entry point.  Observation never adds polls or
 * retries and never changes the command/response policy. */
int sd_open_hc_traced(struct sd_card *card, const struct sd_io *io, uint32_t sectors,
    uint32_t budget, struct sd_trace_log *trace);
/* As above, but require the SDHC/SDXC CSD v2 capacity to equal the plan. */
int sd_open_hc_verified(struct sd_card *card, const struct sd_io *io, uint32_t sectors,
    uint32_t budget, struct sd_trace_log *trace);
/* Discover the nonzero capacity via CSD v2; reject geometry above UINT32_MAX. */
int sd_open_hc_discover(struct sd_card *card, const struct sd_io *io,
    uint32_t budget, struct sd_trace_log *trace);
int sd_read_sector_traced(struct sd_card *card, uint32_t lba, uint8_t *dst,
    uint32_t budget, struct sd_trace_log *trace);
#endif
