#include "virtual_sd.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#ifdef VSD_TEST_FATFS
#include "fatfs_diskio.h"
#include "ff.h"
#include "diskio.h"
#endif

#define CHECK(x) do { if (!(x)) { \
    fprintf(stderr, "%s:%d failed: %s\n", __FILE__, __LINE__, #x); \
    exit(EXIT_FAILURE); } } while (0)

enum { SS = BLOCKDEV_SECTOR_SIZE };

static void blocks(virtual_sd_t *sd)
{
    virtual_sd_session_t a, b;
    blockdev_t view;
    uint8_t src[3 * SS], dst[3 * SS], zero[3 * SS] = {0};
    memset(src, 0xa5, sizeof(src));
    CHECK(!virtual_sd_open(sd, &a));
    CHECK(virtual_sd_open(sd, &b) == BLOCKDEV_IO);
    CHECK(virtual_sd_open(sd, &a) == BLOCKDEV_IO);
    CHECK(!blockdev_slice(&view, &a.dev, blockdev_count(&a.dev) - 3, 3));
    CHECK(!virtual_sd_inject(sd, VSD_WRITE, 1, VSD_FAIL));
    CHECK(blockdev_write(&view, 1, 3, src) == BLOCKDEV_RANGE);
    CHECK(!sd->calls[VSD_WRITE] && !view.completed);
    CHECK(blockdev_write(&view, 0, 3, src) == BLOCKDEV_IO);
    CHECK(view.completed == 1 && sd->calls[VSD_WRITE] == 2 && sd->dirty == 1);
    CHECK(!blockdev_read(&view, 0, 3, dst));
    CHECK(!memcmp(dst, src, SS) && !memcmp(dst + SS, zero, 2 * SS));
    CHECK(!virtual_sd_inject(sd, VSD_READ, 2, VSD_FAIL));
    memset(dst, 0xcc, sizeof(dst));
    CHECK(blockdev_read(&view, 0, 3, dst) == BLOCKDEV_IO);
    CHECK(view.completed == 2 && sd->calls[VSD_READ] == 6);
    CHECK(!memcmp(dst, src, SS) && !memcmp(dst + SS, zero, SS) && dst[2 * SS] == 0xcc);
    CHECK(!virtual_sd_inject(sd, VSD_STATUS, 0, VSD_FAIL));
    CHECK(blockdev_read(&view, 0, 3, dst) == BLOCKDEV_IO);
    CHECK(view.completed == 0 && sd->calls[VSD_READ] == 6);
    virtual_sd_set_readonly(sd, 1);
    CHECK(blockdev_write(&view, 0, 1, zero) == BLOCKDEV_READONLY && !view.completed);
    CHECK(!blockdev_read(&view, 0, 1, dst) && !memcmp(dst, src, SS));
    virtual_sd_set_readonly(sd, 0);
    CHECK(!virtual_sd_inject(sd, VSD_SYNC, 0, VSD_FAIL));
    CHECK(blockdev_sync(&view) == BLOCKDEV_IO && !sd->syncs && sd->dirty == 1);
    CHECK(!blockdev_sync(&view) && sd->syncs == 1 && !sd->dirty);
    CHECK(!blockdev_write(&view, 0, 1, zero));
    CHECK(!virtual_sd_inject(sd, VSD_WRITE, 1, VSD_REMOVE));
    CHECK(blockdev_write(&view, 0, 3, zero) == BLOCKDEV_IO);
    CHECK(view.completed == 1 && !sd->present && !sd->dirty);
    CHECK(blockdev_sync(&view) == BLOCKDEV_IO);
    CHECK(!virtual_sd_close(&a));
    CHECK(virtual_sd_close(&a) == BLOCKDEV_INVALID);
    CHECK(virtual_sd_open(sd, &b) == BLOCKDEV_IO);
    virtual_sd_set_present(sd, 1);
    CHECK(!virtual_sd_open(sd, &b));
    CHECK(blockdev_status(&view) == BLOCKDEV_IO);
    CHECK(!blockdev_read(&b.dev, blockdev_count(&b.dev) - 3, 3, dst));
    CHECK(!memcmp(dst, src, SS) && !memcmp(dst + SS, zero, 2 * SS));
    virtual_sd_set_present(sd, 0);
    virtual_sd_set_present(sd, 1);
    CHECK(blockdev_status(&b.dev) == BLOCKDEV_IO);
    CHECK(!virtual_sd_close(&b));
    puts("PASS blockdev: owner, prefix, write protect, retry, removal, reopen");
}

#ifdef VSD_TEST_FATFS
static void filesystem(virtual_sd_t *sd)
{
    virtual_sd_session_t s;
    FATFS fs;
    CHECK(!virtual_sd_open(sd, &s));
    fatfs_diskio_bind(&s.dev);
    CHECK(f_mount(&fs, "", 1) == FR_OK && fs.fs_type == FS_FAT32);
#if !FF_FS_READONLY
    FIL fp;
    UINT n;
    uint8_t src[SS + 7], dst[sizeof(src)];
    memset(src, 0x3c, sizeof(src));
    virtual_sd_set_readonly(sd, 1);
    CHECK(disk_write(0, src, 0, 1) == RES_WRPRT);
    virtual_sd_set_readonly(sd, 0);
    CHECK(f_open(&fp, "PROBE.BIN", FA_WRITE | FA_CREATE_NEW) == FR_OK);
    CHECK(f_write(&fp, src, sizeof(src), &n) == FR_OK && n == sizeof(src));
    CHECK(!virtual_sd_inject(sd, VSD_SYNC, 0, VSD_FAIL));
    CHECK(f_sync(&fp) == FR_DISK_ERR && sd->dirty);
    CHECK(f_close(&fp) == FR_OK);
    /* FatFs may have cleared FA_MODIFIED despite a failed CTRL_SYNC. */
    CHECK(disk_ioctl(0, CTRL_SYNC, NULL) == RES_OK && !sd->dirty);
    CHECK(f_mount(NULL, "", 0) == FR_OK);
    fatfs_diskio_bind(NULL);
    CHECK(!virtual_sd_close(&s));
    virtual_sd_set_present(sd, 0);
    virtual_sd_set_present(sd, 1);
    CHECK(!virtual_sd_open(sd, &s));
    fatfs_diskio_bind(&s.dev);
    CHECK(f_mount(&fs, "", 1) == FR_OK);
    CHECK(f_open(&fp, "PROBE.BIN", FA_READ) == FR_OK);
    CHECK(f_read(&fp, dst, sizeof(dst), &n) == FR_OK && n == sizeof(dst));
    CHECK(!memcmp(src, dst, sizeof(src)) && f_close(&fp) == FR_OK);
    puts("PASS FatFs: sync error, explicit flush, remount, byte verification");
#else
    CHECK(disk_status(0) == STA_PROTECT);
    puts("PASS FatFs: read-only FAT32 mount");
#endif
    CHECK(f_mount(NULL, "", 0) == FR_OK);
    fatfs_diskio_bind(NULL);
    CHECK(!virtual_sd_close(&s));
}
#endif

int main(void)
{
    virtual_sd_t sd;
    CHECK(!virtual_sd_init(&sd));
    blocks(&sd);
#ifdef VSD_TEST_FATFS
    filesystem(&sd);
#endif
    virtual_sd_destroy(&sd);
    return 0;
}
