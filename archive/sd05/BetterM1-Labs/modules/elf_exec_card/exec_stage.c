/*
 * D2/f2 read-only candidate for an ELF execution handoff.
 *
 * This source deliberately stops after a complete FAT32/ELF reconstruction.
 * The physical execution gate is fail-closed until a board-specific owner
 * proves a disjoint slot and the ARM926 E0-E7 instruction-memory barrier.
 * The CP15 sequence is present for review and is unreachable with the current
 * evidence constants.
 */
#include "fatfs_diskio.h"
#include "ff.h"
#include "elf_loader.h"
#include <stdint.h>
#include <string.h>

#if !FF_FS_READONLY || FF_USE_LFN || FF_FS_EXFAT || defined(D_WRITE)
#error requires short-name read-only FatFs
#endif

enum {
    BASE = 0x015e2000u,
    SLOT_BYTES = 0x5000u,
    STACK_OFFSET = 0x4000u,
    CACHE_LINE = 32u,
    MARK = 0x31475845u, /* "EXG1" */
    HARDWARE_BLOCKED = 9,
};

/* The D2 image, OEM stack and USB/DMA ownership remain unresolved. */
enum {
    HOST_RESERVED_BASE = 0x015da000u,
    HOST_RESERVED_BYTES = 77488u,
    OEM_STACK_BASE = 0x41600000u,
    OEM_STACK_BYTES = 0x4000u,
};

/* Volatile board-evidence latches keep the gate and IMB sequence in the
 * linked binary while their reset values remain fail-closed. */
static volatile uint32_t physical_slot_proven;
static volatile uint32_t imb_e0_e7_proven;

extern uint32_t d_host_count(void);
extern int d_host_read(uint32_t, uint32_t, uint8_t *);

static FATFS fs;
static FIL file;
static struct yi_elf_plan plan;
static uint8_t isolated[SLOT_BYTES], scratch[512];

static int status(void *ctx)
{
    uint32_t *r = ctx;
    return r[3] || r[10] ? BLOCKDEV_IO : 0;
}

static int read_one(void *ctx, uint32_t lba, uint8_t *dst)
{
    uint32_t *r = ctx;
    if (status(ctx) || ++r[30] > 512u) return BLOCKDEV_IO;
    return d_host_read(lba, 1, dst);
}

static int deny(void *ctx, uint32_t lba, const uint8_t *src)
{
    (void)ctx; (void)lba; (void)src;
    return BLOCKDEV_READONLY;
}

static int read_at(void *ctx, uint32_t off, void *dst, uint32_t n)
{
    FIL *fp = ctx;
    UINT got = 0;
    if (off > f_size(fp) || n > f_size(fp) - off) return -1;
    if (f_tell(fp) != off && (f_lseek(fp, off) || f_tell(fp) != off)) return -1;
    return f_read(fp, dst, n, &got) != FR_OK || got != n;
}

static int overlap(uint32_t a, uint32_t as, uint32_t b, uint32_t bs)
{
    uint64_t ae = (uint64_t)a + as, be = (uint64_t)b + bs;
    return (uint64_t)a < be && (uint64_t)b < ae;
}

/*
 * Validate the complete rounded slot against every currently known owner.
 * The host reservation intentionally overlaps this model slot, so this is a
 * proof obligation rather than an assertion that the model address is free.
 */
static uint32_t slot_nonoverlap_proven(void)
{
    if ((BASE & (CACHE_LINE - 1u)) || (SLOT_BYTES & (CACHE_LINE - 1u))) return 0;
    if (overlap(BASE, SLOT_BYTES, HOST_RESERVED_BASE, HOST_RESERVED_BYTES)) return 0;
    if (overlap(BASE, SLOT_BYTES, OEM_STACK_BASE, OEM_STACK_BYTES)) return 0;
    return 1;
}

/* ARM926 IMB, E3 -> E4 -> E6. E5 is platform-specific and remains gated. */
__attribute__((used, noinline, externally_visible)) void arm926_imb(uint32_t base, uint32_t bytes)
{
    uint32_t zero = 0u;
    uint32_t end = base + bytes;
    for (uint32_t mva = base & ~(CACHE_LINE - 1u); mva < end; mva += CACHE_LINE) {
        __asm__ volatile("mcr p15, 0, %0, c7, c10, 1" :: "r"(mva) : "memory");
    }
    __asm__ volatile("mcr p15, 0, %0, c7, c10, 4" :: "r"(zero) : "memory");
    /* External I/D synchronization (E5) needs a platform-proven operation. */
    for (uint32_t mva = base & ~(CACHE_LINE - 1u); mva < end; mva += CACHE_LINE) {
        __asm__ volatile("mcr p15, 0, %0, c7, c5, 1" :: "r"(mva) : "memory");
    }
}

static uint32_t hardware_execution_ready(void)
{
    return physical_slot_proven && imb_e0_e7_proven && slot_nonoverlap_proven();
}

int d_fat_run(uint32_t *r)
{
    static const blockdev_ops_t ops = {read_one, deny, status, status};
    static const struct yi_elf_range allow = {BASE, 0x4000u};
    const struct yi_elf_map map = {&allow, 1, 0, 0, 0, 0};
    const struct yi_elf_ram ram = {isolated, {BASE, 0x4000u}};
    const struct yi_elf_reader reader = {read_at, &file, D_ELF_SIZE};
    blockdev_t dev;
    int result = 1, opened = 0;

    r[16] = D_ELF_CRC;
    r[17] = D_ELF_SIZE;
    r[32] = MARK;
    r[33] = BASE;
    r[34] = SLOT_BYTES;
    r[35] = slot_nonoverlap_proven();
    r[36] = imb_e0_e7_proven;

    if (blockdev_init(&dev, &ops, r, d_host_count())) return result;
    fatfs_diskio_bind(&dev);
    if ((r[18] = f_mount(&fs, "0:", 1)) != FR_OK) goto done;
    r[19] = fs.fs_type;
    r[20] = fs.csize;
    r[21] = fs.volbase;
    result = 2;
    if (fs.fs_type != FS_FAT32) goto done;
    result = 3;
    if ((r[24] = f_open(&file, "0:/TEST.ELF", FA_READ)) != FR_OK) goto done;
    opened = 1;
    r[25] = f_size(&file);
    result = 4;
    if (r[25] != D_ELF_SIZE) goto done;
    result = 5;
    memset(isolated, 0xcc, sizeof isolated);
    if ((r[26] = yi_elf_load(&reader, D_ELF_CRC, &map, &ram, &plan)) != YI_ELF_OK)
        goto done;
    r[27] = plan.count;
    r[28] = plan.entry;
    result = 6;
    if (plan.count != 2u || plan.entry != BASE) goto done;
    for (unsigned i = 0; i < 2u; ++i) {
        const struct yi_elf_segment *s = &plan.segment[i];
        if (s->address != BASE + i * 4096u || s->flags != 5u + i ||
            !s->file_size || s->memory_size > 4096u ||
            (i && s->file_size == s->memory_size)) goto done;
        const uint8_t *bytes = isolated + (s->address - BASE);
        for (uint32_t p = 0; p < s->file_size;) {
            uint32_t n = s->file_size - p;
            if (n > sizeof scratch) n = sizeof scratch;
            if (read_at(&file, s->file_offset + p, scratch, n) ||
                memcmp(scratch, bytes + p, n)) goto done;
            p += n;
        }
        for (uint32_t p = s->file_size; p < s->memory_size; ++p)
            if (bytes[p]) goto done;
        ++r[29];
    }

    /* Never call the loaded entry without both board proofs. */
    result = HARDWARE_BLOCKED;
    if (hardware_execution_ready()) {
        /* Kept unreachable until E0-E7 and the platform E5 operation are proved. */
        arm926_imb(BASE, 0x4000u);
        result = HARDWARE_BLOCKED;
    }

done:
    if (opened && (r[31] = f_close(&file)) != FR_OK && !result) result = 7;
    if (f_mount(NULL, "0:", 0) != FR_OK && !result) result = 8;
    fatfs_diskio_bind(NULL);
    return result;
}
