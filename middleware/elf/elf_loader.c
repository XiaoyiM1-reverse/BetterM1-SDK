#include "elf_loader.h"

enum {
    EH_SIZE = 52, PH_SIZE = 32,
    PT_NULL = 0, PT_LOAD = 1, PT_NOTE = 4, PT_PHDR = 6,
    PT_ARM_EXIDX = 0x70000001, PT_GNU_STACK = 0x6474e551,
    PF_X = 1, PF_MASK = 7
};

static uint32_t u16le(const uint8_t *p)
{
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8);
}

static uint32_t u32le(const uint8_t *p)
{
    return u16le(p) | (u16le(p + 2) << 16);
}

static int range_valid(uint32_t base, uint32_t size)
{
    return size != 0u && size - 1u <= UINT32_MAX - base;
}

static int contains(uint32_t outer, uint32_t length,
                    uint32_t inner, uint32_t size)
{
    return inner >= outer && inner - outer <= length &&
           size <= length - (inner - outer);
}

/* Only nonempty, nonwrapping ranges are compared. */
static int overlaps(uint32_t a, uint32_t as, uint32_t b, uint32_t bs)
{
    return a <= b ? b - a < as : a - b < bs;
}

static int allowed(const struct yi_elf_map *map, uint32_t base, uint32_t size)
{
    uint32_t i;
    for (i = 0; i < map->allowed_count; ++i) {
        const struct yi_elf_range *r = &map->allowed[i];
        if (contains(r->base, r->size, base, size))
            return 1;
    }
    return 0;
}

static int map_valid(const struct yi_elf_map *map)
{
    uint32_t i, j;
    if (!map || !map->allowed || !map->allowed_count ||
        (map->reserved_count && !map->reserved) ||
        (map->alias_count && !map->aliases))
        return 0;
    for (i = 0; i < map->allowed_count; ++i)
        if (!range_valid(map->allowed[i].base, map->allowed[i].size))
            return 0;
    for (i = 0; i < map->reserved_count; ++i)
        if (!range_valid(map->reserved[i].base, map->reserved[i].size))
            return 0;
    for (i = 0; i < map->alias_count; ++i) {
        const struct yi_elf_alias *a = &map->aliases[i];
        if (!range_valid(a->base, a->size) ||
            !allowed(map, a->canonical_base, a->size))
            return 0;
        for (j = 0; j < map->allowed_count; ++j)
            if (overlaps(a->base, a->size, map->allowed[j].base, map->allowed[j].size))
                return 0;
        for (j = 0; j < i; ++j)
            if (overlaps(a->base, a->size, map->aliases[j].base, map->aliases[j].size))
                return 0;
    }
    return 1;
}

static int canonical(const struct yi_elf_map *map, uint32_t base,
                     uint32_t size, uint32_t *address)
{
    uint32_t i;
    if (!range_valid(base, size))
        return 0;
    if (allowed(map, base, size)) {
        *address = base;
        return 1;
    }
    for (i = 0; i < map->alias_count; ++i) {
        const struct yi_elf_alias *a = &map->aliases[i];
        if (contains(a->base, a->size, base, size)) {
            *address = a->canonical_base + (base - a->base);
            return 1;
        }
    }
    return 0;
}

static enum yi_elf_result read_exact(const struct yi_elf_reader *r,
                                      uint32_t off, void *dst, uint32_t size)
{
    if (!contains(0, r->size, off, size))
        return YI_ELF_BOUNDS;
    return size && r->read(r->ctx, off, dst, size) ? YI_ELF_IO : YI_ELF_OK;
}

static enum yi_elf_result check_crc(const struct yi_elf_reader *r, uint32_t expected)
{
    uint8_t bytes[128];
    uint32_t off = 0, crc = UINT32_MAX;
    while (off < r->size) {
        uint32_t i, size = r->size - off;
        enum yi_elf_result rc;
        if (size > sizeof bytes)
            size = sizeof bytes;
        rc = read_exact(r, off, bytes, size);
        if (rc != YI_ELF_OK)
            return rc;
        for (i = 0; i < size; ++i) {
            unsigned bit;
            crc ^= bytes[i];
            for (bit = 0; bit < 8u; ++bit)
                crc = (crc >> 1) ^ (0xedb88320u & (0u - (crc & 1u)));
        }
        off += size;
    }
    return ~crc == expected ? YI_ELF_OK : YI_ELF_CRC;
}

static enum yi_elf_result parse(const struct yi_elf_reader *r,
                                 const struct yi_elf_map *map,
                                 struct yi_elf_plan *plan)
{
    uint8_t h[EH_SIZE];
    uint32_t phoff, phnum, i, count = 0, entry_address = 0;
    uint32_t entry, code, width;
    int entry_found = 0;
    enum yi_elf_result rc = read_exact(r, 0, h, EH_SIZE);
    if (rc != YI_ELF_OK)
        return rc;
    if (h[0] != 0x7fu || h[1] != 'E' || h[2] != 'L' || h[3] != 'F' ||
        h[6] != 1u || u32le(h + 20) != 1u || u16le(h + 40) != EH_SIZE ||
        u16le(h + 42) != PH_SIZE)
        return YI_ELF_FORMAT;
    if (h[4] != 1u || h[5] != 1u || h[7] != 0u || h[8] != 0u ||
        u16le(h + 16) != 2u || u16le(h + 18) != 40u ||
        (u32le(h + 36) & ~UINT32_C(0x200)) != UINT32_C(0x05000000))
        return YI_ELF_UNSUPPORTED;

    phoff = u32le(h + 28);
    phnum = u16le(h + 44);
    if (!phnum || phnum > YI_ELF_MAX_PROGRAM_HEADERS || phoff < EH_SIZE || (phoff & 3u))
        return YI_ELF_FORMAT;
    if (!contains(0, r->size, phoff, phnum * PH_SIZE))
        return YI_ELF_BOUNDS;
    entry = u32le(h + 24);
    code = entry & ~UINT32_C(1);
    width = (entry & 1u) ? 2u : 4u;
    if (code & (width - 1u))
        return YI_ELF_ENTRY;

    for (i = 0; i < phnum; ++i) {
        uint32_t type, off, va, pa, files, mem, flags, align, addr, load_addr, j;
        struct yi_elf_segment *s;
        rc = read_exact(r, phoff + i * PH_SIZE, h, PH_SIZE);
        if (rc != YI_ELF_OK)
            return rc;
        type = u32le(h);
        if (type == PT_NULL)
            continue;
        off = u32le(h + 4);
        files = u32le(h + 16);
        if (type != PT_LOAD && type != PT_NOTE && type != PT_PHDR &&
            type != PT_ARM_EXIDX && type != PT_GNU_STACK)
            return YI_ELF_UNSUPPORTED;
        if (!contains(0, r->size, off, files))
            return YI_ELF_BOUNDS;
        if (type != PT_LOAD)
            continue;
        va = u32le(h + 8);
        pa = u32le(h + 12);
        mem = u32le(h + 20);
        flags = u32le(h + 24);
        align = u32le(h + 28);
        if (files > mem || (flags & ~((uint32_t)PF_MASK)) ||
            (align > 1u && ((align & (align - 1u)) || ((va ^ off) & (align - 1u)))))
            return YI_ELF_FORMAT;
        if (!mem)
            continue;
        if (count == YI_ELF_MAX_SEGMENTS)
            return YI_ELF_FORMAT;
        if (!canonical(map, va, mem, &addr) || !canonical(map, pa, mem, &load_addr) ||
            addr != load_addr)
            return YI_ELF_ADDRESS;
        for (j = 0; j < map->reserved_count; ++j)
            if (overlaps(addr, mem, map->reserved[j].base, map->reserved[j].size))
                return YI_ELF_CONFLICT;
        for (j = 0; j < count; ++j)
            if (overlaps(addr, mem, plan->segment[j].address, plan->segment[j].memory_size))
                return YI_ELF_CONFLICT;
        if ((flags & PF_X) && contains(va, files, code, width)) {
            entry_address = addr + (code - va);
            if (entry_address & (width - 1u))
                return YI_ELF_ENTRY;
            entry_found = 1;
        }
        s = &plan->segment[count++];
        s->file_offset = off;
        s->file_size = files;
        s->memory_size = mem;
        s->vaddr = va;
        s->address = addr;
        s->flags = flags;
    }
    if (!entry_found)
        return YI_ELF_ENTRY;
    plan->entry = entry;
    plan->entry_address = entry_address;
    plan->count = count;
    return YI_ELF_OK;
}

enum yi_elf_result yi_elf_plan(const struct yi_elf_reader *reader,
                               uint32_t expected_crc32,
                               const struct yi_elf_map *map,
                               struct yi_elf_plan *plan)
{
    enum yi_elf_result rc;
    if (!plan)
        return YI_ELF_ARGUMENT;
    plan->count = 0;
    if (!reader || !reader->read || !map_valid(map))
        return YI_ELF_ARGUMENT;
    if (reader->size < EH_SIZE || reader->size > YI_ELF_MAX_IMAGE_SIZE)
        return YI_ELF_BOUNDS;
    rc = check_crc(reader, expected_crc32);
    return rc == YI_ELF_OK ? parse(reader, map, plan) : rc;
}

enum yi_elf_result yi_elf_load(const struct yi_elf_reader *reader,
                               uint32_t expected_crc32,
                               const struct yi_elf_map *map,
                               const struct yi_elf_ram *ram,
                               struct yi_elf_plan *plan)
{
    uint32_t i, count;
    enum yi_elf_result rc;
    if (plan)
        plan->count = 0;
    if (!ram || !ram->bytes || !range_valid(ram->range.base, ram->range.size))
        return YI_ELF_ARGUMENT;
    rc = yi_elf_plan(reader, expected_crc32, map, plan);
    if (rc != YI_ELF_OK)
        return rc;
    count = plan->count;
    plan->count = 0;
    for (i = 0; i < count; ++i) {
        const struct yi_elf_segment *s = &plan->segment[i];
        if (!contains(ram->range.base, ram->range.size, s->address, s->memory_size))
            return YI_ELF_ADDRESS;
    }
    for (i = 0; i < count; ++i) {
        const struct yi_elf_segment *s = &plan->segment[i];
        uint8_t *dst = ram->bytes + (s->address - ram->range.base);
        uint32_t j;
        rc = read_exact(reader, s->file_offset, dst, s->file_size);
        if (rc != YI_ELF_OK)
            return rc;
        for (j = s->file_size; j < s->memory_size; ++j)
            dst[j] = 0;
    }
    plan->count = count;
    return YI_ELF_OK;
}

static int lba_read(void *ctx, uint32_t offset, void *dst, uint32_t size)
{
    struct yi_elf_lba *s = ctx;
    uint8_t *bytes = dst;
    if (!contains(0, s->image_size, offset, size))
        return 1;
    while (size) {
        uint32_t i, sector = offset / YI_ELF_SECTOR_SIZE;
        uint32_t start = offset % YI_ELF_SECTOR_SIZE;
        uint32_t take = YI_ELF_SECTOR_SIZE - start;
        if (take > size)
            take = size;
        if (sector >= s->sector_count ||
            s->read_sector(s->ctx, s->first_lba + sector, s->scratch))
            return 1;
        for (i = 0; i < take; ++i)
            bytes[i] = s->scratch[start + i];
        bytes += take;
        offset += take;
        size -= take;
    }
    return 0;
}

enum yi_elf_result yi_elf_lba_reader(struct yi_elf_lba *source,
                                     struct yi_elf_reader *reader)
{
    if (!source || !reader || !source->read_sector)
        return YI_ELF_ARGUMENT;
    if (!range_valid(source->first_lba, source->sector_count) ||
        !source->image_size || source->image_size > YI_ELF_MAX_IMAGE_SIZE ||
        (source->image_size - 1u) / YI_ELF_SECTOR_SIZE >= source->sector_count)
        return YI_ELF_BOUNDS;
    reader->read = lba_read;
    reader->ctx = source;
    reader->size = source->image_size;
    return YI_ELF_OK;
}
