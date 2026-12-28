#ifndef BSP_BLOCKDEV_H
#define BSP_BLOCKDEV_H
#include <stdint.h>

#define BLOCKDEV_SECTOR_SIZE 512u
enum blockdev_result {
    BLOCKDEV_OK = 0, BLOCKDEV_INVALID = -1, BLOCKDEV_RANGE = -2,
    BLOCKDEV_READONLY = -3, BLOCKDEV_IO = -4
};

struct sd_card;
typedef struct blockdev blockdev_t;

/* Synchronous one-sector callbacks. Zero means success; errors propagate
 * unchanged. status reports readiness, write may return BLOCKDEV_READONLY. */
typedef struct blockdev_ops {
    int (*read)(void *, uint32_t, uint8_t *);
    int (*write)(void *, uint32_t, const uint8_t *);
    int (*sync)(void *);
    int (*status)(void *);
} blockdev_ops_t;

/* Caller-owned; serialize all views of a backend. Keep ops, ctx or card alive
 * and stable until all views are retired. Treat fields as read-only. */
struct blockdev {
    const blockdev_ops_t *ops;
    void *ctx;
    uint32_t first, sectors;
    uint32_t completed; /* successful prefix of the latest read/write */
    uint32_t budget;    /* sd_poll status samples per sector */
};

int blockdev_init(blockdev_t *dev, const blockdev_ops_t *ops, void *ctx, uint32_t sectors);
/* Already opened, exclusively owned card. PIO errors retain sd_result codes.
 * After transport failure retire all views and reopen before further I/O. */
int blockdev_init_sd(blockdev_t *dev, struct sd_card *card, uint32_t budget);
/* Relative to parent, no partition discovery. The result is self-contained. */
int blockdev_slice(blockdev_t *out, const blockdev_t *parent, uint32_t first, uint32_t count);
uint32_t blockdev_count(const blockdev_t *dev);
int blockdev_status(blockdev_t *dev);
int blockdev_sync(blockdev_t *dev);
/* count must be nonzero; buffer must hold count * 512 bytes. No retries or
 * rollback. On failure discard the failing read sector; the failing write
 * sector may be indeterminate. Remaining sectors are not attempted. */
int blockdev_read(blockdev_t *dev, uint32_t lba, uint32_t count, uint8_t *dst);
int blockdev_write(blockdev_t *dev, uint32_t lba, uint32_t count, const uint8_t *src);
#endif
