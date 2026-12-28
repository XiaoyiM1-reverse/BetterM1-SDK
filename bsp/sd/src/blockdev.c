#include "bsp/blockdev.h"
#include "bsp/sd_poll.h"
#include "bsp/sdhci.h"

static int valid_ops(const blockdev_ops_t *ops)
{
    return ops && ops->read && ops->write && ops->sync && ops->status;
}

int blockdev_init(blockdev_t *dev, const blockdev_ops_t *ops, void *ctx, uint32_t sectors)
{
    if (!dev || !valid_ops(ops) || !sectors) return BLOCKDEV_INVALID;
    *dev = (blockdev_t){ops, ctx, 0, sectors, 0, 0};
    return BLOCKDEV_OK;
}

static int card_valid(const struct sd_card *card)
{
    return card && card->rca && card->sectors && card->io &&
           card->io->read && card->io->write;
}

static int pio_status(void *ctx)
{
    const blockdev_t *dev = ctx;
    const struct sd_card *card = dev->ctx;
    if (!card_valid(card) || dev->first + dev->sectors > card->sectors) return SD_INVALID;
    uint32_t present = card->io->read(card->io->ctx, SDH_PRESENT);
    return (present & SDH_CARD_STABLE) == SDH_CARD_STABLE ? SD_OK : SD_CARD;
}

static int pio_read(void *ctx, uint32_t lba, uint8_t *dst)
{
    const blockdev_t *dev = ctx;
    return sd_read_sector(dev->ctx, lba, dst, dev->budget);
}

static int pio_write(void *ctx, uint32_t lba, const uint8_t *src)
{
    const blockdev_t *dev = ctx;
    return sd_write_sector(dev->ctx, lba, src, dev->budget);
}

/* No write cache: sd_write_sector already waits for CMD13 ready/TRAN. */
static const blockdev_ops_t pio_ops = {pio_read, pio_write, pio_status, pio_status};

static void *backend(blockdev_t *dev)
{
    /* Resolve at dispatch, so copied views never point into the parent. */
    return dev->ops == &pio_ops ? dev : dev->ctx;
}

int blockdev_init_sd(blockdev_t *dev, struct sd_card *card, uint32_t budget)
{
    if (!dev || !card_valid(card) || !budget) return BLOCKDEV_INVALID;
    *dev = (blockdev_t){&pio_ops, card, 0, card->sectors, 0, budget};
    return BLOCKDEV_OK;
}

uint32_t blockdev_count(const blockdev_t *dev)
{
    if (!dev || !valid_ops(dev->ops) || dev->first > UINT32_MAX - dev->sectors) return 0;
    return dev->sectors;
}

static int check_range(const blockdev_t *dev, uint32_t lba, uint32_t count)
{
    uint32_t sectors = blockdev_count(dev);
    if (!sectors || !count) return BLOCKDEV_INVALID;
    if (lba >= sectors || count > sectors - lba) return BLOCKDEV_RANGE;
    return BLOCKDEV_OK;
}

int blockdev_slice(blockdev_t *out, const blockdev_t *parent, uint32_t first, uint32_t count)
{
    if (!out) return BLOCKDEV_INVALID;
    int rc = check_range(parent, first, count);
    if (rc) return rc;
    *out = *parent;
    out->first += first;
    out->sectors = count;
    out->completed = 0;
    return BLOCKDEV_OK;
}

int blockdev_status(blockdev_t *dev)
{
    if (!blockdev_count(dev)) return BLOCKDEV_INVALID;
    return dev->ops->status(backend(dev));
}

int blockdev_sync(blockdev_t *dev)
{
    if (!blockdev_count(dev)) return BLOCKDEV_INVALID;
    return dev->ops->sync(backend(dev));
}

static int transfer(blockdev_t *dev, uint32_t lba, uint32_t count,
                    uint8_t *dst, const uint8_t *src)
{
    if (!dev) return BLOCKDEV_INVALID;
    dev->completed = 0;
    if (!dst && !src) return BLOCKDEV_INVALID;
    int rc = check_range(dev, lba, count);
    if (rc) return rc;
#if SIZE_MAX <= UINT32_MAX
    if (count > SIZE_MAX / BLOCKDEV_SECTOR_SIZE) return BLOCKDEV_RANGE;
#endif
    rc = blockdev_status(dev);
    if (rc) return rc;
    void *ctx = backend(dev);
    lba += dev->first;
    while (dev->completed < count) {
        if (src) {
            rc = dev->ops->write(ctx, lba, src);
            if (rc) return rc;
            src += BLOCKDEV_SECTOR_SIZE;
        } else {
            rc = dev->ops->read(ctx, lba, dst);
            if (rc) return rc;
            dst += BLOCKDEV_SECTOR_SIZE;
        }
        ++dev->completed;
        ++lba;
    }
    return BLOCKDEV_OK;
}

int blockdev_read(blockdev_t *dev, uint32_t lba, uint32_t count, uint8_t *dst)
{
    return transfer(dev, lba, count, dst, 0);
}

int blockdev_write(blockdev_t *dev, uint32_t lba, uint32_t count, const uint8_t *src)
{
    return transfer(dev, lba, count, 0, src);
}
