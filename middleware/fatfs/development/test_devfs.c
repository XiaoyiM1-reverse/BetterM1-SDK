#include "devfs.h"
#include "virtual_sd.h"
#include "ff.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define CHECK(x) do { if (!(x)) { fprintf(stderr, "%d: %s\n", __LINE__, #x); exit(1); } } while (0)
static virtual_sd_t card;
static virtual_sd_session_t session;
static uint8_t input[DEVFS_LIMIT], output[DEVFS_LIMIT];
static const uint8_t digits[] = "123456789";
static int corrupt;
static const blockdev_ops_t *original;

static int bad_read(void *ctx, uint32_t sector, uint8_t *dst)
{
    int rc = original->read(ctx, sector, dst);
    if (!rc && corrupt && !memcmp(dst, input, 512)) {
        dst[100] ^= 1;
        corrupt = 0;
    }
    return rc;
}

static int visit(void *ctx, const char *name, uint32_t size, int directory)
{
    if (!directory && !strcmp(name, "TEST.ELF")) *(uint32_t *)ctx = size;
    return 0;
}

static void restart(void)
{
    devfs_discard();
    CHECK(!virtual_sd_close(&session));
    virtual_sd_set_present(&card, 0);
    virtual_sd_set_present(&card, 1);
    CHECK(!virtual_sd_open(&card, &session));
    CHECK(!devfs_mount(&session.dev));
}

static void expect(const uint8_t *data, uint32_t size)
{
    uint32_t actual;
    CHECK(!devfs_size(&actual) && actual == size);
    CHECK(!devfs_read(0, output, DEVFS_LIMIT, &actual) && actual == size);
    CHECK(!memcmp(output, data, size));
    CHECK(!devfs_read(size, output, 10, &actual) && actual == 0);
    CHECK(devfs_read(size + 1, output, 1, &actual) == DEVFS_RANGE);
}

#ifdef DEVFS_TEST_ONLINE
#include "yl_online.h"
static void protocol(void)
{
    static const yl_sd_ops ops = DEVFS_SD_OPS_INIT;
    uint8_t begin[] = {1,3,0,0,0,
        0xba,0x78,0x16,0xbf,0x8f,0x01,0xcf,0xea,0x41,0x41,0x40,0xde,0x5d,0xae,0x22,0x23,
        0xb0,0x03,0x61,0xa3,0x96,0x17,0x7a,0x9c,0xb4,0x10,0xff,0x61,0xf2,0x00,0x15,0xad};
    uint8_t chunk[] = {0,0,0,0,'a','b','c'}, read[] = {1,0,0,0,0};
    size_t n;
    yl_set_sd(&ops);
    for (int i = 0; i < 3; ++i) {
        begin[5] = i == 1 ? 0 : 0xba;
        CHECK(!yl_request(0x21, begin, sizeof begin, output, &n));
        CHECK(!yl_request(0x22, chunk, sizeof chunk, output, &n));
        CHECK(!yl_request(0x24, read, sizeof read, output, &n) && n == 9 && !memcmp(output, digits, 9));
        if (!i) yl_disconnect();
        else CHECK(yl_request(0x23, NULL, 0, output, &n) == (i == 1 ? YL_HASH : YL_OK));
    }
    CHECK(!yl_request(0x24, read, sizeof read, output, &n) && n == 3 && !memcmp(output, "abc", 3));
    yl_set_sd(NULL);
    puts("YL02 + FatFs: disconnect, SHA-256 mismatch, publish, download OK");
}
#endif

int main(void)
{
    uint32_t n = 0;
    uint64_t before, after;
    for (uint32_t i = 0; i < DEVFS_LIMIT; ++i) input[i] = (uint8_t)(i * 17 + i / 512);
    CHECK(!virtual_sd_init(&card));
    CHECK(!virtual_sd_open(&card, &session));
    CHECK(!virtual_sd_inject(&card, VSD_READ, 0, VSD_FAIL));
    CHECK(devfs_mount(&session.dev) == DEVFS_IO);
    CHECK(!devfs_mount(&session.dev));
    CHECK(devfs_mount(&session.dev) == DEVFS_STATE);
    CHECK(!devfs_free(&before) && before > DEVFS_LIMIT);
    CHECK(!devfs_create(input, 777));
    CHECK(devfs_create(input, 2) == DEVFS_STATE);
    CHECK(!devfs_append(input + 777, 450));
    CHECK(!devfs_list(visit, &n) && n == 1227);
    CHECK(!devfs_free(&after) && after < before);
    CHECK(!devfs_sync() && !card.dirty);
    CHECK(!devfs_unmount());
    restart();
    expect(input, 1227);
    CHECK(devfs_replace(digits, 9, 0) == DEVFS_VERIFY);
    expect(input, 1227);
    CHECK(devfs_begin(NULL, 0) == DEVFS_RANGE);
    CHECK(devfs_begin(NULL, DEVFS_LIMIT + 1) == DEVFS_RANGE);
    CHECK(!devfs_begin(NULL, DEVFS_LIMIT));
    CHECK(devfs_unmount() == DEVFS_STATE);
    CHECK(devfs_write(NULL, 2, input, 1) == DEVFS_RANGE);
    CHECK(devfs_commit(NULL) == DEVFS_STATE);
    for (uint32_t pos = 0; pos < DEVFS_LIMIT;) {
        uint32_t count = DEVFS_LIMIT - pos;
        if (count > 124) count = 124;
        CHECK(!devfs_write(NULL, pos, input + pos, count));
        pos += count;
    }
    CHECK(!devfs_fetch(NULL, 1, 510, output, 124, &n) && n == 124 && !memcmp(output, input + 510, n));
    CHECK(!devfs_commit(NULL));
    expect(input, DEVFS_LIMIT);
    CHECK(devfs_append(digits, 1) == DEVFS_RANGE);
    CHECK(!devfs_replace(digits, 9, 0xcbf43926u));
    expect(digits, 9);
    puts("FAT32: create, append, list, space, CRC, 1 MiB stream, remount OK");

    const vsd_op_t errors[] = {VSD_READ, VSD_WRITE, VSD_SYNC};
    for (size_t i = 0; i < sizeof errors / sizeof errors[0]; ++i) {
        CHECK(!devfs_begin(NULL, 600));
        CHECK(!devfs_write(NULL, 0, input, 600));
        CHECK(!virtual_sd_inject(&card, errors[i], 0, VSD_REMOVE));
        CHECK(devfs_commit(NULL) == DEVFS_IO);
        devfs_abort(NULL);
        CHECK(devfs_unmount() != DEVFS_OK);
        restart();
        expect(digits, 9);
    }
    CHECK(!devfs_unmount());
    blockdev_t view = session.dev;
    original = view.ops;
    blockdev_ops_t ops = *original;
    ops.read = bad_read;
    view.ops = &ops;
    CHECK(!devfs_mount(&view));
    CHECK(!devfs_begin(NULL, 512));
    CHECK(!devfs_write(NULL, 0, input, 512));
    corrupt = 1;
    CHECK(devfs_commit(NULL) == DEVFS_VERIFY && !corrupt);
    devfs_abort(NULL);
    expect(digits, 9);
    CHECK(!devfs_unmount());
    restart();
    /* Remove at the second rename's sync, after moving the old file. */
    CHECK(f_unlink("0:/BETTERM1/TEST.BAK") == FR_OK);
    CHECK(!devfs_begin(NULL, 512));
    CHECK(!devfs_write(NULL, 0, input, 512));
    CHECK(!devfs_fetch(NULL, 1, 0, output, 512, &n) && n == 512);
    CHECK(!virtual_sd_inject(&card, VSD_SYNC, 1, VSD_REMOVE));
    CHECK(devfs_commit(NULL) == DEVFS_IO && !card.present);
    restart();
    expect(digits, 9);
    puts("FAT32: readback corruption, removal during read/write/sync, rename recovery OK");
#ifdef DEVFS_TEST_ONLINE
    protocol();
#endif
    CHECK(!devfs_delete());
    CHECK(!devfs_unmount());
    restart();
    CHECK(devfs_size(&n) == DEVFS_STATE);
    CHECK(!devfs_free(&after) && after == before);
    CHECK(!virtual_sd_inject(&card, VSD_SYNC, 0, VSD_FAIL));
    CHECK(devfs_unmount() == DEVFS_IO);
    devfs_discard();
    CHECK(!virtual_sd_close(&session));
    virtual_sd_destroy(&card);
    puts("FAT32: delete, space reclamation and unmount error OK");
    return 0;
}
