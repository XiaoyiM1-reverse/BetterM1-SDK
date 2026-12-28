/* Host-only: a bounded file-backed device with deterministic fault injection. */
#define _CRT_SECURE_NO_WARNINGS
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "bsp/blockdev.h"
#include "fatfs_diskio.h"
#include "ff.h"
#include "diskio.h"

/* Keep the I/O calls and checks active in Release builds. */
#define CHECK(expr) do { if (!(expr)) { \
    fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #expr); \
    exit(EXIT_FAILURE); \
} } while (0)

enum { SECTOR = BLOCKDEV_SECTOR_SIZE, FRAGMENT_SIZE = 1703, RESULT_SIZE = 2229 };
typedef struct {
    FILE *image;
    uint32_t sectors, bad_read;
    unsigned writes, syncs;
    int offline, read_error, write_error, sync_error;
} card_t;

static int read_sector(void *ctx, uint32_t lba, uint8_t *data)
{
    card_t *card = ctx;
    CHECK(lba < card->sectors);
    if (card->read_error || lba == card->bad_read) return BLOCKDEV_IO;
    CHECK(fseek(card->image, (long)lba * SECTOR, SEEK_SET) == 0);
    CHECK(fread(data, 1, SECTOR, card->image) == SECTOR);
    return BLOCKDEV_OK;
}

static int write_sector(void *ctx, uint32_t lba, const uint8_t *data)
{
    card_t *card = ctx;
    CHECK(lba < card->sectors);
    if (card->write_error) return card->write_error;
    CHECK(fseek(card->image, (long)lba * SECTOR, SEEK_SET) == 0);
    CHECK(fwrite(data, 1, SECTOR, card->image) == SECTOR);
    ++card->writes;
    return BLOCKDEV_OK;
}

static int sync_card(void *ctx)
{
    card_t *card = ctx;
    ++card->syncs;
    if (card->sync_error) return card->sync_error;
    CHECK(fflush(card->image) == 0);
    return BLOCKDEV_OK;
}

static int status_card(void *ctx)
{
    return ((card_t *)ctx)->offline ? BLOCKDEV_IO : BLOCKDEV_OK;
}

static void check_disk(blockdev_t *dev, card_t *card)
{
    BYTE buf[2 * SECTOR] = {0};
    LBA_t sectors = 0;
    WORD size = 0;
    DWORD block = 0;
    CHECK(disk_status(0) & STA_NOINIT);
    CHECK(disk_read(0, buf, 0, 1) == RES_NOTRDY);
    fatfs_diskio_bind(dev);
    card->offline = 1;
    CHECK(disk_initialize(0) & STA_NOINIT);
    CHECK(disk_read(0, buf, 0, 1) == RES_NOTRDY);
    card->offline = 0;
    CHECK(disk_initialize(0) == (FF_FS_READONLY ? STA_PROTECT : 0));
    CHECK(disk_ioctl(0, GET_SECTOR_COUNT, &sectors) == RES_OK && sectors == card->sectors);
    CHECK(disk_ioctl(0, GET_SECTOR_SIZE, &size) == RES_OK && size == SECTOR);
    CHECK(disk_ioctl(0, GET_BLOCK_SIZE, &block) == RES_OK && block != 0);
    CHECK(disk_read(1, buf, 0, 1) == RES_PARERR);
    CHECK(disk_read(0, NULL, 0, 1) == RES_PARERR);
    CHECK(disk_read(0, buf, 0, 0) == RES_PARERR);
    CHECK(disk_read(0, buf, sectors - 1, 2) == RES_PARERR);
#if !FF_FS_READONLY
    CHECK(disk_write(0, buf, sectors - 1, 2) == RES_PARERR);
    card->write_error = BLOCKDEV_READONLY;
    CHECK(disk_write(0, buf, 0, 1) == RES_WRPRT);
    card->write_error = BLOCKDEV_IO;
    CHECK(disk_write(0, buf, 0, 1) == RES_ERROR);
    card->write_error = 0;
#endif
    CHECK(card->writes == 0);
    card->bad_read = 1;
    CHECK(disk_read(0, buf, 0, 2) == RES_ERROR && dev->completed == 1);
    CHECK(buf[510] == 0x55 && buf[511] == 0xaa);
    card->bad_read = UINT32_MAX;
}

static void check_fragment(void)
{
    FIL file;
    BYTE buf[FRAGMENT_SIZE + 19];
    UINT n;
    CHECK(f_open(&file, "MISSING.BIN", FA_READ) == FR_NO_FILE);
    CHECK(f_open(&file, "FRAG.BIN", FA_READ) == FR_OK);
    CHECK(f_size(&file) == FRAGMENT_SIZE);
    memset(buf, 0xee, sizeof(buf));
    CHECK(f_read(&file, buf, sizeof(buf), &n) == FR_OK && n == FRAGMENT_SIZE);
    for (UINT i = 0; i < n; ++i)
        CHECK(buf[i] == (BYTE)(i * 37u + (i >> 8) + 11u));
    CHECK(buf[n] == 0xee && f_eof(&file));
    CHECK(f_read(&file, buf, 1, &n) == FR_OK && n == 0);
    CHECK(f_lseek(&file, 507) == FR_OK);
    CHECK(f_read(&file, buf, 42, &n) == FR_OK && n == 42);
    CHECK(memcmp(buf, buf + 507, 42) == 0);
    CHECK(f_close(&file) == FR_OK);
}

static void check_roundtrip(card_t *card)
{
    FATFS fs;
    CHECK(f_mount(&fs, "", 1) == FR_OK && fs.fs_type == FS_FAT32);
    check_fragment();
#if !FF_FS_READONLY
    FIL file;
    BYTE data[RESULT_SIZE], actual[RESULT_SIZE];
    UINT n;
    for (UINT i = 0; i < RESULT_SIZE; ++i) data[i] = (BYTE)(i * 13u + (i >> 9));
    CHECK(f_open(&file, "RESULT.BIN", FA_WRITE | FA_CREATE_NEW) == FR_OK);
    CHECK(f_write(&file, data, 17, &n) == FR_OK && n == 17);
    CHECK(f_write(&file, data + 17, RESULT_SIZE - 17, &n) == FR_OK && n == RESULT_SIZE - 17);
    unsigned before = card->syncs;
    CHECK(f_sync(&file) == FR_OK && card->syncs > before && card->writes > 0);
    CHECK(f_close(&file) == FR_OK);
    CHECK(f_mount(NULL, "", 0) == FR_OK);
    memset(&fs, 0, sizeof(fs));
    CHECK(f_mount(&fs, "", 1) == FR_OK);
    CHECK(f_open(&file, "RESULT.BIN", FA_READ) == FR_OK);
    CHECK(f_size(&file) == RESULT_SIZE);
    CHECK(f_read(&file, actual, sizeof(actual), &n) == FR_OK && n == RESULT_SIZE);
    CHECK(memcmp(actual, data, sizeof(data)) == 0);
    CHECK(f_close(&file) == FR_OK);
    check_fragment();
#else
    CHECK(card->writes == 0);
#endif
    CHECK(f_mount(NULL, "", 0) == FR_OK);
}

static void check_faults(card_t *card)
{
    FATFS fs;
    card->bad_read = 0;
    CHECK(f_mount(&fs, "", 1) == FR_DISK_ERR);
    card->bad_read = UINT32_MAX;
    FIL file;
    BYTE buf[SECTOR] = {0};
    UINT n;
    CHECK(f_mount(&fs, "", 1) == FR_OK);
    CHECK(f_open(&file, "FRAG.BIN", FA_READ) == FR_OK);
    card->read_error = BLOCKDEV_IO;
    CHECK(f_read(&file, buf, SECTOR, &n) == FR_DISK_ERR && n == 0);
    card->read_error = 0;
#if !FF_FS_READONLY
    CHECK(f_mount(NULL, "", 0) == FR_OK);
    CHECK(f_mount(&fs, "", 1) == FR_OK);
    CHECK(f_open(&file, "RESULT.BIN", FA_WRITE) == FR_OK);
    card->write_error = BLOCKDEV_IO;
    CHECK(f_write(&file, buf, SECTOR, &n) == FR_DISK_ERR && n == 0);
    card->write_error = 0;
    CHECK(f_mount(NULL, "", 0) == FR_OK); /* discard aborted file */
    CHECK(f_mount(&fs, "", 1) == FR_OK);
    CHECK(f_open(&file, "RESULT.BIN", FA_WRITE) == FR_OK);
    buf[0] = 0;
    CHECK(f_write(&file, buf, 1, &n) == FR_OK && n == 1); /* first byte remains 0 */
    card->sync_error = BLOCKDEV_IO;
    CHECK(f_sync(&file) == FR_DISK_ERR);
#endif
    CHECK(f_mount(NULL, "", 0) == FR_OK);
}

int main(int argc, char **argv)
{
    static const blockdev_ops_t ops = {read_sector, write_sector, sync_card, status_card};
    blockdev_t dev;
    card_t card = {0};
    CHECK(argc == 2);
    card.image = fopen(argv[1], FF_FS_READONLY ? "rb" : "r+b");
    if (!card.image) perror(argv[1]);
    CHECK(card.image && fseek(card.image, 0, SEEK_END) == 0);
    long length = ftell(card.image);
    CHECK(length > 0 && length % SECTOR == 0);
    card.sectors = (uint32_t)(length / SECTOR);
    card.bad_read = UINT32_MAX;
    CHECK(blockdev_init(&dev, &ops, &card, card.sectors) == BLOCKDEV_OK);
    check_disk(&dev, &card);
    check_roundtrip(&card);
    check_faults(&card);
    fatfs_diskio_bind(NULL);
    CHECK(disk_status(0) & STA_NOINIT);
    CHECK(fclose(card.image) == 0);
    return EXIT_SUCCESS;
}
