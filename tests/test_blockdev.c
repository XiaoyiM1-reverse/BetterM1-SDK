#include "bsp/blockdev.h"
#include "bsp/sd_poll.h"
#include "bsp/sdhci.h"
#include <string.h>

#define CHECK(x) do { if (!(x)) return __LINE__; } while (0)

struct disk {
    uint32_t calls, last, fail_at;
    int status, sync;
    uint8_t data[4][BLOCKDEV_SECTOR_SIZE];
};

static int record(struct disk *d, uint32_t lba)
{
    d->last = lba;
    if (++d->calls == d->fail_at) return BLOCKDEV_IO;
    return lba < 4 ? 0 : BLOCKDEV_RANGE;
}

static int read_one(void *ctx, uint32_t lba, uint8_t *dst)
{
    struct disk *d = ctx;
    int rc = record(d, lba);
    if (!rc) memcpy(dst, d->data[lba], BLOCKDEV_SECTOR_SIZE);
    return rc;
}

static int write_one(void *ctx, uint32_t lba, const uint8_t *src)
{
    struct disk *d = ctx;
    int rc = record(d, lba);
    if (!rc) memcpy(d->data[lba], src, BLOCKDEV_SECTOR_SIZE);
    return rc;
}

static int sync_disk(void *ctx) { return ((struct disk *)ctx)->sync; }
static int status_disk(void *ctx) { return ((struct disk *)ctx)->status; }

static int test_disk(void)
{
    const blockdev_ops_t ops = {read_one, write_one, sync_disk, status_disk};
    const blockdev_ops_t missing = {read_one, write_one, 0, status_disk};
    blockdev_t dev = {0}, part;
    struct disk d = {0};
    uint8_t data[3 * BLOCKDEV_SECTOR_SIZE];
    CHECK(!blockdev_count(0) && !blockdev_count(&dev));
    CHECK(blockdev_status(&dev) && blockdev_sync(0));
    CHECK(blockdev_init(&dev, &missing, &d, 4) == BLOCKDEV_INVALID);
    CHECK(blockdev_init(&dev, &ops, &d, 0) == BLOCKDEV_INVALID);
    CHECK(!blockdev_init(&dev, &ops, &d, 4));
    CHECK(!blockdev_slice(&part, &dev, 1, 3));
    CHECK(!blockdev_slice(&part, &part, 1, 2));
    CHECK(blockdev_count(&dev) == 4 && blockdev_count(&part) == 2);
    CHECK(blockdev_slice(&part, &part, 1, 2) == BLOCKDEV_RANGE);
    CHECK(blockdev_slice(&part, &dev, 0, 0) == BLOCKDEV_INVALID);
    CHECK(blockdev_write(&part, 1, 2, data) == BLOCKDEV_RANGE);
    CHECK(blockdev_read(&part, UINT32_MAX, 2, data) == BLOCKDEV_RANGE);
    CHECK(blockdev_read(&part, 1, UINT32_MAX, data) == BLOCKDEV_RANGE);
    CHECK(blockdev_read(&part, 0, 0, data) == BLOCKDEV_INVALID);
    CHECK(blockdev_read(&part, 0, 1, 0) == BLOCKDEV_INVALID);
    CHECK(blockdev_write(&part, 0, 1, 0) == BLOCKDEV_INVALID);
    d.status = BLOCKDEV_IO;
    CHECK(blockdev_write(&part, 0, 2, data) == BLOCKDEV_IO && !d.calls);
    d.status = 0;
    d.sync = BLOCKDEV_IO;
    CHECK(blockdev_sync(&part) == BLOCKDEV_IO);
    for (unsigned i = 0; i < sizeof data; ++i) data[i] = (uint8_t)(1 + i / 512);
    CHECK(!blockdev_write(&part, 0, 2, data));
    CHECK(part.completed == 2 && d.calls == 2 && d.last == 3);
    CHECK(!d.data[1][511] && d.data[2][0] == 1 && d.data[3][511] == 2);
    memset(data, 0, sizeof data);
    CHECK(!blockdev_read(&part, 0, 2, data));
    CHECK(data[511] == 1 && data[512] == 2 && !data[1024]);
    d.fail_at = d.calls + 2;
    memset(data, 7, sizeof data);
    CHECK(blockdev_write(&dev, 1, 3, data) == BLOCKDEV_IO);
    CHECK(dev.completed == 1 && d.last == 2 && d.calls == d.fail_at);
    CHECK(d.data[1][511] == 7 && d.data[2][0] == 1 && d.data[3][0] == 2);
    d.fail_at = d.calls + 2;
    memset(data, 0, sizeof data);
    CHECK(blockdev_read(&dev, 1, 3, data) == BLOCKDEV_IO);
    CHECK(dev.completed == 1 && d.calls == d.fail_at && data[0] == 7 && !data[1024]);
    CHECK(blockdev_read(&dev, 4, 1, data) == BLOCKDEV_RANGE && !dev.completed);
    CHECK(!blockdev_init(&dev, &ops, &d, UINT32_MAX));
    CHECK(!blockdev_slice(&part, &dev, UINT32_MAX - 2, 2));
    CHECK(blockdev_slice(&part, &part, 1, UINT32_MAX) == BLOCKDEV_RANGE);
    d.fail_at = d.calls + 1;
    CHECK(blockdev_read(&part, 1, 1, data) == BLOCKDEV_IO && d.last == UINT32_MAX - 1);
    return 0;
}

/* Minimal register fixture: one sector at a time, failing CMD17 on LBA 3. */
struct host {
    uint32_t present, status, arg, words, value, commands, checks, last;
};

static uint32_t reg_read(void *ctx, uint32_t reg)
{
    struct host *h = ctx;
    switch (reg) {
    case SDH_PRESENT: return h->present | ((h->status & 0x30u) << 6);
    case SDH_ENABLE: return 16;
    case SDH_STATUS: return h->status;
    case SDH_RESP: return 0x900;
    case SDH_FIFO:
        if (++h->words == 128) h->status = 2;
        return h->value;
    default: return 0;
    }
}

static void reg_write(void *ctx, uint32_t reg, uint32_t val)
{
    struct host *h = ctx;
    switch (reg) {
    case SDH_ARG: h->arg = val; break;
    case SDH_STATUS: h->status &= ~val; break;
    case SDH_FIFO:
        h->value = val;
        if (++h->words == 128) h->status = 2;
        break;
    case SDH_ISSUE:
        ++h->commands;
        if ((val >> 24) == 13) {
            ++h->checks;
            h->status = 1;
        } else {
            h->last = h->arg;
            h->words = 0;
            if ((val >> 24) == 24) h->status = 17;
            if ((val >> 24) == 17) h->status = h->arg == 3 ? 0x28000u : 33u;
        }
        break;
    }
}

static int test_pio(void)
{
    struct host h = {0};
    const struct sd_io io = {&h, reg_read, reg_write};
    struct sd_card card = {&io, 5, 0xabcd0000};
    blockdev_t dev, part;
    uint8_t buf[3 * BLOCKDEV_SECTOR_SIZE];
    CHECK(blockdev_init_sd(&dev, &card, 0) == BLOCKDEV_INVALID);
    CHECK(!blockdev_init_sd(&dev, &card, 6));
    CHECK(!blockdev_slice(&part, &dev, 2, 3));
    CHECK(blockdev_status(&part) == SD_CARD && blockdev_sync(&dev) == SD_CARD);
    h.present = 0xb0000u;
    memset(buf, 42, sizeof buf);
    CHECK(!blockdev_write(&part, 0, 1, buf));
    CHECK(h.last == 2 && h.checks == 1 && h.words == 128);
    CHECK(!blockdev_sync(&part) && h.commands == 2);
    memset(buf, 0, sizeof buf);
    CHECK(blockdev_read(&part, 0, 3, buf) == SD_CRC);
    CHECK(h.commands == 4 && part.completed == 1 && h.last == 3);
    CHECK(buf[511] == 42 && !buf[1024] && !card.rca);
    CHECK(blockdev_status(&dev) && blockdev_sync(&part));
    CHECK(blockdev_write(&part, 0, 1, buf) && !part.completed && h.commands == 4);
    return 0;
}

int main(void)
{
    int rc = test_disk();
    return rc ? rc : test_pio();
}
