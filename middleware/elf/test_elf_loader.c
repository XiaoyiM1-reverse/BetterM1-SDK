#include "elf_loader.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define CHECK(x) do { if (!(x)) { fprintf(stderr, "%s:%d: %s\n", \
    __FILE__, __LINE__, #x); exit(EXIT_FAILURE); } } while (0)

enum { PH0 = 52, PH1 = 84, OFF0 = 508, OFF1 = 640, IMAGE_SIZE = 700 };
enum { SIM_SIZE = 0x10000, ALIAS = 0x100000, FIRST_LBA = 9 };

static const struct yi_elf_range window = {0, SIM_SIZE};
static const struct yi_elf_alias alias = {ALIAS, 0, SIM_SIZE};
static const struct yi_elf_map map = {&window, 1, NULL, 0, &alias, 1};

static uint8_t image[IMAGE_SIZE];
static uint8_t bytes[SIM_SIZE];
static struct yi_elf_plan plan;
static const struct yi_elf_ram ram = {bytes, {0, sizeof bytes}};

struct mem_reader {
    const uint8_t *data;
    uint32_t size;
    int fault; /* 1 = CRC read error; 2 = segment copy read error. */
};

struct sector_reader {
    const uint8_t *data;
    uint32_t size, first_lba, fail_lba;
};

static int read_mem(void *ctx, uint32_t off, void *dst, uint32_t n)
{
    const struct mem_reader *m = ctx;
    CHECK(off <= m->size && n <= m->size - off);
    if (m->fault == 1 || (m->fault == 2 && off == OFF1 && n == 4))
        return 1;
    memcpy(dst, m->data + off, n);
    return 0;
}

static int read_sector(void *ctx, uint32_t lba, uint8_t *dst)
{
    const struct sector_reader *m = ctx;
    uint32_t off, n;
    CHECK(lba >= m->first_lba);
    off = (lba - m->first_lba) * YI_ELF_SECTOR_SIZE;
    CHECK(off < m->size);
    if (lba == m->fail_lba)
        return 1;
    n = m->size - off;
    if (n > YI_ELF_SECTOR_SIZE)
        n = YI_ELF_SECTOR_SIZE;
    memset(dst, 0xa9, YI_ELF_SECTOR_SIZE); /* Unused last-sector tail. */
    memcpy(dst, m->data + off, n);
    return 0;
}

static int read_file(void *ctx, uint32_t off, void *dst, uint32_t n)
{
    FILE *f = ctx;
    return fseek(f, (long)off, SEEK_SET) || fread(dst, 1, n, f) != n;
}

/* Independent 4-bit table implementation and standard '123456789' vector. */
static uint32_t crc32(const uint8_t *p, uint32_t size)
{
    static const uint32_t tab[16] = {
        0, 0x1db71064, 0x3b6e20c8, 0x26d930ac,
        0x76dc4190, 0x6b6b51f4, 0x4db26158, 0x5005713c,
        0xedb88320, 0xf00f9344, 0xd6d6a3e8, 0xcb61b38c,
        0x9b64c2b0, 0x86d3d2d4, 0xa00ae278, 0xbdbdf21c
    };
    uint32_t i, c = UINT32_MAX;
    for (i = 0; i < size; ++i) {
        c ^= p[i];
        c = (c >> 4) ^ tab[c & 15];
        c = (c >> 4) ^ tab[c & 15];
    }
    return ~c;
}

static void put16(unsigned at, uint32_t x)
{
    image[at] = (uint8_t)x;
    image[at + 1] = (uint8_t)(x >> 8);
}

static void put32(unsigned at, uint32_t x)
{
    put16(at, x);
    put16(at + 2, x >> 16);
}

static void fixture(void)
{
    static const uint8_t ident[] = {0x7f, 'E', 'L', 'F', 1, 1, 1};
    unsigned i;
    memset(image, 0, sizeof image);
    memcpy(image, ident, sizeof ident);
    put16(16, 2); put16(18, 40); put32(20, 1);
    put32(28, PH0); put32(36, 0x05000200);
    put16(40, 52); put16(42, 32); put16(44, 2);
    put32(PH0, 1); put32(PH0 + 4, OFF0);
    put32(PH0 + 16, 8); put32(PH0 + 20, 8);
    put32(PH0 + 24, 5); put32(PH0 + 28, 4);
    put32(PH1, 1); put32(PH1 + 4, OFF1);
    put32(PH1 + 8, ALIAS + 32); put32(PH1 + 12, 32);
    put32(PH1 + 16, 4); put32(PH1 + 20, 12);
    put32(PH1 + 24, 6); put32(PH1 + 28, 4);
    for (i = 0; i < 8; ++i)
        image[OFF0 + i] = (uint8_t)(0x70u + i);
    for (i = 0; i < 4; ++i)
        image[OFF1 + i] = (uint8_t)(0x80u + i);
}

static void unchanged(void)
{
    unsigned i;
    for (i = 0; i < sizeof bytes; ++i)
        CHECK(bytes[i] == 0x55);
}

static void check_memory(const uint8_t *file, uint32_t filesize)
{
    uint32_t i, j;
    CHECK(plan.count != 0);
    for (i = 0; i < sizeof bytes; ++i) {
        uint8_t expected = 0x55;
        for (j = 0; j < plan.count; ++j) {
            const struct yi_elf_segment *s = &plan.segment[j];
            if (i >= s->address && i - s->address < s->memory_size) {
                uint32_t rel = i - s->address;
                CHECK(s->file_offset <= filesize && s->file_size <= filesize - s->file_offset);
                expected = rel < s->file_size ? file[s->file_offset + rel] : 0;
                break;
            }
        }
        CHECK(bytes[i] == expected);
    }
}

static void check_load(const struct yi_elf_reader *r, const uint8_t *file)
{
    const uint32_t crc = crc32(file, r->size);
    memset(bytes, 0x55, sizeof bytes);
    CHECK(yi_elf_plan(r, crc, &map, &plan) == YI_ELF_OK);
    unchanged();
    CHECK(yi_elf_load(r, crc, &map, &ram, &plan) == YI_ELF_OK);
    check_memory(file, r->size);
}

static void check_lba(const uint8_t *file, uint32_t size)
{
    struct sector_reader sectors = {file, size, FIRST_LBA, UINT32_MAX};
    struct yi_elf_lba source;
    struct yi_elf_reader r;
    uint8_t tmp[24];
    source.read_sector = read_sector;
    source.ctx = &sectors;
    source.first_lba = FIRST_LBA;
    source.sector_count = (size - 1) / YI_ELF_SECTOR_SIZE + 1;
    source.image_size = size;
    CHECK(yi_elf_lba_reader(&source, &r) == YI_ELF_OK);
    CHECK(r.read(r.ctx, 508, tmp, sizeof tmp) == 0);
    CHECK(memcmp(tmp, file + 508, sizeof tmp) == 0);
    CHECK(r.read(r.ctx, size - 1, tmp, 1) == 0 && tmp[0] == file[size - 1]);
    CHECK(r.read(r.ctx, size - 1, tmp, 2) != 0);
    check_load(&r, file);
    sectors.fail_lba = FIRST_LBA + 1;
    memset(bytes, 0x55, sizeof bytes);
    CHECK(yi_elf_load(&r, crc32(file, size), &map, &ram, &plan) == YI_ELF_IO);
    CHECK(plan.count == 0);
    unchanged();
    source.first_lba = UINT32_MAX;
    CHECK(yi_elf_lba_reader(&source, &r) == YI_ELF_BOUNDS);
    source.first_lba = FIRST_LBA;
    source.sector_count = 1;
    CHECK(yi_elf_lba_reader(&source, &r) == YI_ELF_BOUNDS);
}

static void synthetic(void)
{
    static const struct {
        unsigned offset, width;
        uint32_t value;
        enum yi_elf_result want;
    } cases[] = {
        {0, 4, 0, YI_ELF_FORMAT},
        {4, 2, 0x0102, YI_ELF_UNSUPPORTED}, {4, 2, 0x0201, YI_ELF_UNSUPPORTED},
        {16, 2, 3, YI_ELF_UNSUPPORTED}, {18, 2, 3, YI_ELF_UNSUPPORTED},
        {36, 4, 0x05000400, YI_ELF_UNSUPPORTED}, {36, 4, 0x05800200, YI_ELF_UNSUPPORTED},
        {42, 2, 31, YI_ELF_FORMAT}, {44, 2, 33, YI_ELF_FORMAT},
        {28, 4, 0xfffffffcu, YI_ELF_BOUNDS}, {28, 4, 48, YI_ELF_FORMAT},
        {PH1, 4, 2, YI_ELF_UNSUPPORTED}, {PH1, 4, 3, YI_ELF_UNSUPPORTED},
        {PH1, 4, 7, YI_ELF_UNSUPPORTED}, {PH1 + 4, 4, 0xfffffffcu, YI_ELF_BOUNDS},
        {PH1 + 20, 4, 3, YI_ELF_FORMAT}, {PH1 + 20, 4, UINT32_MAX, YI_ELF_ADDRESS},
        {PH1 + 28, 4, 3, YI_ELF_FORMAT}, {PH1 + 28, 4, 128, YI_ELF_FORMAT},
        {PH0 + 12, 4, 8, YI_ELF_ADDRESS}, {PH0 + 24, 4, 7u << 4, YI_ELF_FORMAT},
        {PH0 + 16, 4, 3, YI_ELF_ENTRY}, {PH0 + 24, 4, 4, YI_ELF_ENTRY},
        {24, 4, 2, YI_ELF_ENTRY}, {24, 4, ALIAS + 32, YI_ELF_ENTRY},
        {24, 4, 0x20, YI_ELF_ENTRY}, {24, 4, 0x1000, YI_ELF_ENTRY}
    };
    struct mem_reader m = {image, sizeof image, 0};
    const struct yi_elf_reader r = {read_mem, &m, sizeof image};
    const struct yi_elf_range reserved = {40, 4};
    const struct yi_elf_alias top_alias = {UINT32_MAX - 7, 0, 8};
    struct yi_elf_map guarded = map;
    struct yi_elf_ram short_ram = ram;
    struct yi_elf_reader truncated = r;
    size_t i;
    CHECK(crc32((const uint8_t *)"123456789", 9) == UINT32_C(0xcbf43926));
    fixture();
    check_load(&r, image);
    CHECK(plan.entry == 0 && plan.entry_address == 0 && plan.count == 2);
    CHECK(plan.segment[1].address == 32 && plan.segment[1].vaddr == ALIAS + 32);
    check_lba(image, sizeof image);

    for (i = 0; i < sizeof cases / sizeof cases[0]; ++i) {
        enum yi_elf_result actual;
        fixture();
        if (cases[i].width == 2)
            put16(cases[i].offset, cases[i].value);
        else
            put32(cases[i].offset, cases[i].value);
        memset(bytes, 0x55, sizeof bytes);
        actual = yi_elf_load(&r, crc32(image, r.size), &map, &ram, &plan);
        if (actual != cases[i].want)
            fprintf(stderr, "case %zu: got %d, expected %d\n", i, actual, cases[i].want);
        CHECK(actual == cases[i].want && plan.count == 0);
        unchanged();
    }
    fixture();
    put32(PH1 + 8, ALIAS); put32(PH1 + 12, 0);
    CHECK(yi_elf_load(&r, crc32(image, r.size), &map, &ram, &plan) == YI_ELF_CONFLICT);
    unchanged();

    fixture();
    guarded.reserved = &reserved; guarded.reserved_count = 1;
    CHECK(yi_elf_load(&r, crc32(image, r.size), &guarded, &ram, &plan) == YI_ELF_CONFLICT);
    short_ram.range.size = 40;
    CHECK(yi_elf_load(&r, crc32(image, r.size), &map, &short_ram, &plan) == YI_ELF_ADDRESS);
    CHECK(yi_elf_load(&r, crc32(image, r.size) ^ 1u, &map, &ram, &plan) == YI_ELF_CRC);
    truncated.size = 96;
    CHECK(yi_elf_load(&truncated, crc32(image, truncated.size), &map, &ram, &plan) == YI_ELF_BOUNDS);
    truncated.size = 51;
    CHECK(yi_elf_load(&truncated, 0, &map, &ram, &plan) == YI_ELF_BOUNDS);
    truncated.size = YI_ELF_MAX_IMAGE_SIZE + 1;
    CHECK(yi_elf_load(&truncated, 0, &map, &ram, &plan) == YI_ELF_BOUNDS);
    m.fault = 1;
    CHECK(yi_elf_load(&r, crc32(image, r.size), &map, &ram, &plan) == YI_ELF_IO);
    unchanged();
    m.fault = 2;
    CHECK(yi_elf_load(&r, crc32(image, r.size), &map, &ram, &plan) == YI_ELF_IO);
    CHECK(plan.count == 0 && bytes[0] == image[OFF0]); /* Scratch may be partial. */
    m.fault = 0;
    put32(24, ALIAS + 3); put32(PH0 + 8, ALIAS);
    check_load(&r, image);
    CHECK(plan.entry == ALIAS + 3 && plan.entry_address == 2);

    fixture();
    guarded = map;
    guarded.aliases = &top_alias;
    put32(PH0 + 8, UINT32_MAX - 7);
    put32(PH1 + 8, 32);
    put32(24, UINT32_MAX - 3);
    memset(bytes, 0x55, sizeof bytes);
    CHECK(yi_elf_load(&r, crc32(image, r.size), &guarded, &ram, &plan) == YI_ELF_OK);
    CHECK(plan.entry == UINT32_MAX - 3 && plan.entry_address == 4);
    check_memory(image, sizeof image);
    put32(PH0 + 20, 9); /* Address span would wrap past 0xffffffff. */
    memset(bytes, 0x55, sizeof bytes);
    CHECK(yi_elf_load(&r, crc32(image, r.size), &guarded, &ram, &plan) == YI_ELF_ADDRESS);
    CHECK(plan.count == 0);
    unchanged();
}

static void real_main(const char *path)
{
    FILE *f = fopen(path, "rb");
    struct yi_elf_reader r;
    uint8_t *main_image;
    long size;
    uint32_t i;
    int has_initialized_data_and_bss = 0;
    CHECK(f && fseek(f, 0, SEEK_END) == 0);
    size = ftell(f);
    CHECK(size >= 532 && (unsigned long)size <= YI_ELF_MAX_IMAGE_SIZE);
    CHECK(fseek(f, 0, SEEK_SET) == 0);
    main_image = malloc((size_t)size);
    CHECK(main_image && fread(main_image, 1, (size_t)size, f) == (size_t)size);
    r.read = read_file; r.ctx = f; r.size = (uint32_t)size;
    check_load(&r, main_image);
    CHECK(plan.entry == 0 && plan.entry_address == 0 && plan.count == 2);
    for (i = 0; i < plan.count; ++i) {
        const struct yi_elf_segment *s = &plan.segment[i];
        printf("MAIN segment %u: off=0x%x addr=0x%x file=0x%x mem=0x%x flags=%u\n",
               (unsigned)i, (unsigned)s->file_offset, (unsigned)s->address,
               (unsigned)s->file_size, (unsigned)s->memory_size, (unsigned)s->flags);
        if ((s->flags & 2) && s->file_size > 0 && s->memory_size > s->file_size)
            has_initialized_data_and_bss = 1;
    }
    CHECK(has_initialized_data_and_bss);
    check_lba(main_image, r.size);
    printf("MAIN: %ld bytes, CRC32=%08x; file reader and fixed LBA agree\n",
           size, (unsigned)crc32(main_image, r.size));
    free(main_image);
    CHECK(fclose(f) == 0);
}

int main(int argc, char **argv)
{
    CHECK(argc <= 2);
    if (argc == 2)
        real_main(argv[1]);
    else
        synthetic();
    return 0;
}
