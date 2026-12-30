#include "devfs.h"
#include "fatfs_diskio.h"
#include "ff.h"
#include "diskio.h"
#include <stddef.h>

#if FF_FS_READONLY || FF_FS_LOCK || FF_FS_REENTRANT
#error DevFS requires the SDK single-owner read-write FatFs profile
#endif

#define ROOT "0:/BETTERM1"
#define LIVE ROOT "/TEST.ELF"
#define TEMP ROOT "/TEST.TMP"
#define BACK ROOT "/TEST.BAK"

enum phase { OFF, IDLE, WRITING, SEALED, FAULT };
static struct {
    FATFS fs;
    FIL file;
    enum phase phase;
    uint32_t expected, written, crc;
    uint8_t buffer[512];
} volume;

static int fault(void)
{
    volume.phase = FAULT;
    return DEVFS_IO;
}

static uint32_t update(uint32_t crc, const uint8_t *p, uint32_t n)
{
    while (n--) {
        crc ^= *p++;
        for (unsigned i = 0; i < 8; ++i)
            crc = (crc >> 1) ^ ((0u - (crc & 1u)) & 0xedb88320u);
    }
    return crc;
}

/* 1 regular file, 0 absent, -1 inaccessible or wrong type. */
static int lookup(const char *path, uint32_t *size)
{
    FILINFO info;
    FRESULT r = f_stat(path, &info);
    if (r == FR_NO_FILE) return 0;
    if (r != FR_OK || (info.fattrib & AM_DIR)) {
        fault();
        return -1;
    }
    if (size) *size = info.fsize;
    return 1;
}

static int remove_if_present(const char *path)
{
    int found = lookup(path, NULL);
    if (found < 0 || (found && f_unlink(path) != FR_OK)) return fault();
    return DEVFS_OK;
}

void devfs_discard(void)
{
    if (volume.phase != OFF) {
        /* FF_FS_LOCK=0; f_mount(NULL) invalidates even a failed close. */
        (void)f_mount(NULL, "0:", 0);
        fatfs_diskio_bind(NULL);
        volume.phase = OFF;
    }
}

static int register_volume(void)
{
    return f_mount(&volume.fs, "0:", 1) == FR_OK && volume.fs.fs_type == FS_FAT32;
}

int devfs_mount(blockdev_t *dev)
{
    FILINFO info;
    if (!dev) return DEVFS_ARGUMENT;
    if (volume.phase != OFF) return DEVFS_STATE;
    fatfs_diskio_bind(dev);
    volume.phase = FAULT;
    if (!register_volume()) goto failed;
    FRESULT r = f_stat(ROOT, &info);
    if (r == FR_NO_FILE) {
        if (f_mkdir(ROOT) != FR_OK) goto failed;
    } else if (r != FR_OK || !(info.fattrib & AM_DIR)) goto failed;
    int live = lookup(LIVE, NULL);
    if (live < 0) goto failed;
    int backup = lookup(BACK, NULL);
    if (backup < 0 || (!live && backup && f_rename(BACK, LIVE) != FR_OK)) goto failed;
    volume.phase = IDLE;
    return DEVFS_OK;
failed:
    devfs_discard();
    return DEVFS_IO;
}

int devfs_sync(void)
{
    if (volume.phase == OFF || volume.phase == FAULT) return DEVFS_STATE;
    if (volume.phase == WRITING && f_sync(&volume.file) != FR_OK) return fault();
    return disk_ioctl(0, CTRL_SYNC, NULL) == RES_OK ? DEVFS_OK : fault();
}

int devfs_unmount(void)
{
    if (volume.phase != IDLE) return DEVFS_STATE;
    if (devfs_sync() || f_mount(NULL, "0:", 0) != FR_OK) return fault();
    fatfs_diskio_bind(NULL);
    volume.phase = OFF;
    return DEVFS_OK;
}

int devfs_size(uint32_t *size)
{
    if (!size) return DEVFS_ARGUMENT;
    if (volume.phase != IDLE) return DEVFS_STATE;
    int found = lookup(LIVE, size);
    return found < 0 ? DEVFS_IO : found ? DEVFS_OK : DEVFS_STATE;
}

int devfs_free(uint64_t *bytes)
{
    FATFS *fs;
    DWORD clusters;
    if (!bytes) return DEVFS_ARGUMENT;
    if (volume.phase != IDLE) return DEVFS_STATE;
    if (f_getfree("0:", &clusters, &fs) != FR_OK) return fault();
    *bytes = (uint64_t)clusters * fs->csize * FF_MAX_SS;
    return DEVFS_OK;
}

int devfs_list(devfs_visit visit, void *ctx)
{
    DIR dir;
    FILINFO info;
    if (!visit) return DEVFS_ARGUMENT;
    if (volume.phase != IDLE) return DEVFS_STATE;
    if (f_opendir(&dir, ROOT) != FR_OK) return fault();
    for (;;) {
        if (f_readdir(&dir, &info) != FR_OK) return fault();
        if (!info.fname[0] || visit(ctx, info.fname, info.fsize, !!(info.fattrib & AM_DIR))) break;
    }
    return f_closedir(&dir) == FR_OK ? DEVFS_OK : fault();
}

int devfs_begin(void *ctx, uint32_t size)
{
    (void)ctx;
    if (volume.phase != IDLE) return DEVFS_STATE;
    if (!size || size > DEVFS_LIMIT) return DEVFS_RANGE;
    if (remove_if_present(TEMP) || f_open(&volume.file, TEMP, FA_CREATE_NEW | FA_WRITE) != FR_OK)
        return fault();
    volume.phase = WRITING;
    volume.expected = size;
    volume.written = 0;
    volume.crc = UINT32_MAX;
    return DEVFS_OK;
}

int devfs_write(void *ctx, uint32_t offset, const uint8_t *data, uint32_t size)
{
    UINT n;
    (void)ctx;
    if (volume.phase != WRITING) return DEVFS_STATE;
    if (!data || !size) return DEVFS_ARGUMENT;
    if (offset != volume.written || size > volume.expected - offset) return DEVFS_RANGE;
    if (f_write(&volume.file, data, size, &n) != FR_OK || n != size) return fault();
    volume.crc = update(volume.crc, data, size);
    volume.written += size;
    return DEVFS_OK;
}

static int seal(void)
{
    if (volume.phase == SEALED) return DEVFS_OK;
    if (volume.phase != WRITING || volume.written != volume.expected) return DEVFS_STATE;
    /* Drop FatFs's shared tiny-mode sector window before verifying. */
    if (devfs_sync() || f_close(&volume.file) != FR_OK || !register_volume() ||
        f_open(&volume.file, TEMP, FA_READ) != FR_OK) return fault();
    volume.phase = SEALED;
    return DEVFS_OK;
}

static int read_at(FIL *f, uint32_t offset, uint8_t *data, uint32_t capacity,
                   uint32_t *actual)
{
    UINT n;
    uint32_t size = f_size(f);
    if (offset > size || size > DEVFS_LIMIT) return DEVFS_RANGE;
    if (capacity > size - offset) capacity = size - offset;
    if ((f_tell(f) != offset && f_lseek(f, offset) != FR_OK) ||
        f_read(f, data, capacity, &n) != FR_OK || n != capacity) return fault();
    *actual = n;
    return DEVFS_OK;
}

int devfs_fetch(void *ctx, int staged, uint32_t offset, uint8_t *data,
                uint32_t capacity, uint32_t *actual)
{
    (void)ctx;
    if (!actual || !data) return DEVFS_ARGUMENT;
    *actual = 0;
    if (staged) {
        int r = seal();
        return r ? r : read_at(&volume.file, offset, data, capacity, actual);
    }
    if (volume.phase == OFF || volume.phase == FAULT) return DEVFS_STATE;
    FIL published;
    FRESULT opened = f_open(&published, LIVE, FA_READ);
    if (opened == FR_NO_FILE) return DEVFS_STATE;
    if (opened != FR_OK) return fault();
    int r = read_at(&published, offset, data, capacity, actual);
    if (r == DEVFS_IO || f_close(&published) != FR_OK) return fault();
    return r;
}

int devfs_read(uint32_t offset, uint8_t *data, uint32_t capacity, uint32_t *actual)
{
    return devfs_fetch(NULL, 0, offset, data, capacity, actual);
}

int devfs_commit(void *ctx)
{
    (void)ctx;
    int r = seal();
    if (r) return r;
    if (f_lseek(&volume.file, 0) != FR_OK) return fault();
    uint32_t crc = UINT32_MAX, left = f_size(&volume.file);
    if (left != volume.expected) return DEVFS_VERIFY;
    while (left) {
        UINT n, chunk = left > sizeof volume.buffer ? sizeof volume.buffer : left;
        if (f_read(&volume.file, volume.buffer, chunk, &n) != FR_OK || n != chunk) return fault();
        crc = update(crc, volume.buffer, n);
        left -= n;
    }
    if (crc != volume.crc) return DEVFS_VERIFY;
    if (f_close(&volume.file) != FR_OK) return fault();
    int live = lookup(LIVE, NULL);
    if (live < 0) return DEVFS_IO;
    if (live && (remove_if_present(BACK) || f_rename(LIVE, BACK) != FR_OK)) return fault();
    /* A failed rename can have reached disk. Do not perform speculative undo. */
    if (f_rename(TEMP, LIVE) != FR_OK) return fault();
    volume.phase = IDLE;
    return DEVFS_OK;
}

void devfs_abort(void *ctx)
{
    (void)ctx;
    if (volume.phase != WRITING && volume.phase != SEALED) return;
    if (f_close(&volume.file) != FR_OK) {
        fault();
        return;
    }
    if (!remove_if_present(TEMP)) volume.phase = IDLE;
}

static int finish(int result)
{
    if (!result) result = devfs_commit(NULL);
    if (result) devfs_abort(NULL);
    return result;
}

int devfs_replace(const uint8_t *data, uint32_t size, uint32_t crc32)
{
    if (!data) return DEVFS_ARGUMENT;
    int r = devfs_begin(NULL, size);
    if (r) return r;
    r = devfs_write(NULL, 0, data, size);
    if (!r && ~volume.crc != crc32) r = DEVFS_VERIFY;
    return finish(r);
}

int devfs_create(const uint8_t *data, uint32_t size)
{
    if (!data) return DEVFS_ARGUMENT;
    if (volume.phase != IDLE) return DEVFS_STATE;
    int live = lookup(LIVE, NULL);
    if (live) return live < 0 ? DEVFS_IO : DEVFS_STATE;
    int r = devfs_begin(NULL, size);
    return r ? r : finish(devfs_write(NULL, 0, data, size));
}

int devfs_append(const uint8_t *data, uint32_t size)
{
    uint32_t old;
    if (!data || !size) return DEVFS_ARGUMENT;
    int r = devfs_size(&old);
    if (r) return r;
    if (old > DEVFS_LIMIT || size > DEVFS_LIMIT - old) return DEVFS_RANGE;
    r = devfs_begin(NULL, old + size);
    if (r) return r;
    FIL source;
    if (f_open(&source, LIVE, FA_READ) != FR_OK) return fault();
    while (volume.written < old) {
        uint32_t left = old - volume.written;
        UINT n, chunk = left > sizeof volume.buffer ? sizeof volume.buffer : left;
        if (f_read(&source, volume.buffer, chunk, &n) != FR_OK || n != chunk ||
            devfs_write(NULL, volume.written, volume.buffer, n)) return fault();
    }
    if (f_close(&source) != FR_OK) return fault();
    return finish(devfs_write(NULL, old, data, size));
}

int devfs_delete(void)
{
    if (volume.phase != IDLE) return DEVFS_STATE;
    if (remove_if_present(BACK) || remove_if_present(TEMP)) return DEVFS_IO;
    return remove_if_present(LIVE);
}
