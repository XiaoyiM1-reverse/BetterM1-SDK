#include "card_verify.h"
#include "fatfs_diskio.h"
#include "ff.h"
#include <stddef.h>

#if !FF_FS_READONLY || FF_USE_LFN || FF_FS_EXFAT || FF_FS_REENTRANT || FF_FS_LOCK
#error CardVerify requires the SDK single-owner read-only FatFs profile
#endif

#define ROOT "0:/BETTERM1"
static FATFS volume;
static uint8_t chunk[BLOCKDEV_SECTOR_SIZE];
static int busy;

static int allowed(uint32_t size)
{
    static const uint32_t sizes[] = {0, 1, 511, 512, 513, 4096, 32768, 65537, 1048576};
    for (size_t i = 0; i < sizeof sizes / sizeof sizes[0]; ++i)
        if (size == sizes[i]) return 1;
    return 0;
}

static int failure(FRESULT r)
{
    if (r == FR_NO_FILE || r == FR_NO_PATH) return CARD_VERIFY_MISSING;
    if (r == FR_NO_FILESYSTEM) return CARD_VERIFY_FORMAT;
    return CARD_VERIFY_IO;
}

static int list(card_verify_report *report, card_verify_visit visit, void *ctx)
{
    DIR dir;
    FILINFO entry;
    FRESULT r = f_opendir(&dir, ROOT);
    if (r != FR_OK) return failure(r);
    int result = CARD_VERIFY_OK;
    for (;;) {
        r = f_readdir(&dir, &entry);
        if (r != FR_OK) { result = failure(r); break; }
        if (!entry.fname[0]) break;
        ++report->entries;
        if (visit(ctx, entry.fname, entry.fsize, !!(entry.fattrib & AM_DIR))) {
            result = CARD_VERIFY_CANCELLED;
            break;
        }
    }
    return f_closedir(&dir) == FR_OK ? result : CARD_VERIFY_IO;
}

static int stream(uint32_t size, card_verify_report *report, card_verify_send send, void *ctx)
{
    FIL file;
    char path[] = ROOT "/F0000000.BIN";
    uint32_t digits = size;
    for (unsigned i = 0; i < 7; ++i) {
        path[sizeof path - sizeof ".BIN" - 1 - i] = (char)('0' + digits % 10);
        digits /= 10;
    }
    FRESULT r = f_open(&file, path, FA_READ);
    if (r != FR_OK) return failure(r);
    report->file_bytes = f_size(&file);
    int result = report->file_bytes == size ? CARD_VERIFY_OK : CARD_VERIFY_SIZE;
    while (result == CARD_VERIFY_OK && report->sent < size) {
        UINT n, want = size - report->sent;
        if (want > sizeof chunk) want = sizeof chunk;
        if (f_read(&file, chunk, want, &n) != FR_OK || n != want)
            result = CARD_VERIFY_IO;
        else if (send(ctx, report->sent, chunk, n))
            result = CARD_VERIFY_CANCELLED;
        else
            report->sent += n;
    }
    return f_close(&file) == FR_OK ? result : CARD_VERIFY_IO;
}

int card_verify_run(blockdev_t *dev, uint32_t size, card_verify_report *report,
                    card_verify_visit visit, card_verify_send send, void *ctx)
{
    if (busy) return CARD_VERIFY_BUSY;
    if (!dev || !report || !visit || !send || !allowed(size)) return CARD_VERIFY_ARGUMENT;
    busy = 1;
    *report = (card_verify_report){0};
    uint32_t sectors = blockdev_count(dev);
    report->device_bytes = (uint64_t)sectors * BLOCKDEV_SECTOR_SIZE;
    fatfs_diskio_bind(dev);
    FRESULT r = f_mount(&volume, "0:", 1);
    int result;
    if (r != FR_OK) {
        result = failure(r);
    } else {
        uint64_t data_sectors = (uint64_t)(volume.n_fatent - 2u) * volume.csize;
        if (volume.fs_type != FS_FAT32 || volume.database < volume.volbase ||
            volume.database + data_sectors > sectors) {
            result = CARD_VERIFY_FORMAT;
        } else {
            report->cluster_bytes = volume.csize * BLOCKDEV_SECTOR_SIZE;
            report->data_bytes = data_sectors * BLOCKDEV_SECTOR_SIZE;
            result = list(report, visit, ctx);
            if (result == CARD_VERIFY_OK) result = stream(size, report, send, ctx);
        }
    }
    /* Even failed immediate mounts register the work area. */
    if (f_mount(NULL, "0:", 0) != FR_OK) result = CARD_VERIFY_IO;
    fatfs_diskio_bind(NULL);
    busy = 0;
    return result;
}
