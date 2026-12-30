/* D2 task ABI, staging only. Virtual addresses are offsets, never pointers. */
#include "fatfs_diskio.h"
#include "ff.h"
#include "elf_loader.h"
#include <string.h>
#if !FF_FS_READONLY || FF_USE_LFN || FF_FS_EXFAT || defined(D_WRITE)
#error requires short-name read-only FatFs
#endif
enum { BASE = 0x015e2000, SIZE = 0x4000, MARK = 0x31475453 };
extern uint32_t d_host_count(void);
extern int d_host_read(uint32_t, uint32_t, uint8_t *);
static FATFS fs;
static FIL file;
static struct yi_elf_plan plan;
static uint8_t isolated[SIZE], scratch[512];

static int status(void *ctx) {
    uint32_t *r = ctx;
    return r[3] || r[10] ? BLOCKDEV_IO : 0;
}
static int read_one(void *ctx, uint32_t lba, uint8_t *dst) {
    uint32_t *r = ctx;
    if (status(ctx) || ++r[30] > 512) return BLOCKDEV_IO;
    return d_host_read(lba, 1, dst);
}
static int deny(void *ctx, uint32_t lba, const uint8_t *src) {
    (void)ctx; (void)lba; (void)src;
    return BLOCKDEV_READONLY;
}
static int read_at(void *ctx, uint32_t off, void *dst, uint32_t n) {
    FIL *fp = ctx;
    UINT got = 0;
    if (off > f_size(fp) || n > f_size(fp) - off) return -1;
    if (f_tell(fp) != off && (f_lseek(fp, off) || f_tell(fp) != off)) return -1;
    return f_read(fp, dst, n, &got) != FR_OK || got != n;
}

int d_fat_run(uint32_t *r) {
    static const blockdev_ops_t ops = {read_one, deny, status, status};
    static const struct yi_elf_range allow = {BASE, SIZE};
    const struct yi_elf_map map = {&allow, 1, 0, 0, 0, 0};
    const struct yi_elf_ram ram = {isolated, {BASE, SIZE}};
    const struct yi_elf_reader reader = {read_at, &file, D_ELF_SIZE};
    blockdev_t dev;
    int result = 1, opened = 0;
    r[16] = D_ELF_CRC; r[17] = D_ELF_SIZE; r[32] = MARK;
    if (blockdev_init(&dev, &ops, r, d_host_count())) return result;
    fatfs_diskio_bind(&dev);
    if ((r[18] = f_mount(&fs, "0:", 1)) != FR_OK) goto done;
    r[19] = fs.fs_type; r[20] = fs.csize; r[21] = fs.volbase;
    result = 2;
    if (fs.fs_type != FS_FAT32) goto done;
    result = 3;
    if ((r[24] = f_open(&file, "0:/TEST.ELF", FA_READ)) != FR_OK) goto done;
    opened = 1; r[25] = f_size(&file);
    result = 4;
    if (r[25] != D_ELF_SIZE) goto done;
    result = 5;
    memset(isolated, 0xcc, sizeof isolated);
    if ((r[26] = yi_elf_load(&reader, D_ELF_CRC, &map, &ram, &plan)) != YI_ELF_OK) goto done;
    r[27] = plan.count; r[28] = plan.entry;
    result = 6;
    if (plan.count != 2 || plan.entry != BASE) goto done;
    for (unsigned i = 0; i < 2; ++i) {
        const struct yi_elf_segment *s = &plan.segment[i];
        if (s->address != BASE + i * 4096 || s->flags != 5 + i ||
            !s->file_size || s->memory_size > 4096 ||
            (i && s->file_size == s->memory_size)) goto done;
        const uint8_t *bytes = isolated + (s->address - BASE);
        for (uint32_t p = 0; p < s->file_size;) {
            uint32_t n = s->file_size - p;
            if (n > sizeof scratch) n = sizeof scratch;
            if (read_at(&file, s->file_offset + p, scratch, n) || memcmp(scratch, bytes + p, n)) goto done;
            p += n;
        }
        for (uint32_t p = s->file_size; p < s->memory_size; ++p)
            if (bytes[p]) goto done;
        ++r[29];
    }
    result = 0;
done:
    if (opened && (r[31] = f_close(&file)) != FR_OK && !result) result = 7;
    if (f_mount(NULL, "0:", 0) != FR_OK && !result) result = 8;
    fatfs_diskio_bind(NULL);
    return result;
}
