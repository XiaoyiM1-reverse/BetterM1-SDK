#ifndef YI_ELF_LOADER_H
#define YI_ELF_LOADER_H

#include <stdint.h>

#define YI_ELF_MAX_SEGMENTS 16u
#define YI_ELF_MAX_PROGRAM_HEADERS 32u
#define YI_ELF_MAX_IMAGE_SIZE (32u * 1024u * 1024u)
#define YI_ELF_SECTOR_SIZE 512u

enum yi_elf_result {
    YI_ELF_OK = 0,
    YI_ELF_ARGUMENT,
    YI_ELF_BOUNDS,
    YI_ELF_IO,
    YI_ELF_CRC,
    YI_ELF_FORMAT,
    YI_ELF_UNSUPPORTED,
    YI_ELF_ADDRESS,
    YI_ELF_CONFLICT,
    YI_ELF_ENTRY
};

/* Return zero only for an exact read. Bytes and length must remain stable
 * for the entire plan/load call. Reader and RAM backing must not overlap. */
typedef int (*yi_elf_read_fn)(void *ctx, uint32_t offset, void *dst, uint32_t size);
struct yi_elf_reader {
    yi_elf_read_fn read;
    void *ctx;
    uint32_t size;
};

struct yi_elf_range { uint32_t base, size; };
struct yi_elf_alias { uint32_t base, canonical_base, size; };

/* Identity mapping within allowed windows, plus explicitly declared aliases.
 * All allowed/reserved ranges use canonical addresses, not alias addresses. */
struct yi_elf_map {
    const struct yi_elf_range *allowed;
    uint32_t allowed_count;
    const struct yi_elf_range *reserved;
    uint32_t reserved_count;
    const struct yi_elf_alias *aliases;
    uint32_t alias_count;
};

struct yi_elf_segment {
    uint32_t file_offset, file_size, memory_size;
    uint32_t vaddr, address, flags;
};

struct yi_elf_plan {
    uint32_t count;        /* Zero unless the operation succeeds. */
    uint32_t entry;        /* ELF execution address, including Thumb bit. */
    uint32_t entry_address; /* Canonical address, stripped of Thumb bit. */
    struct yi_elf_segment segment[YI_ELF_MAX_SEGMENTS];
};

/* Caller-owned isolated simulated RAM. All output and input objects must be
 * distinct from the RAM buffer; ELF addresses are never C pointers. */
struct yi_elf_ram {
    uint8_t *bytes;
    struct yi_elf_range range;
};

/* Always checks the whole input against the independently supplied CRC-32
 * (ISO-HDLC). This detects corruption, not authorship. */
enum yi_elf_result yi_elf_plan(const struct yi_elf_reader *reader,
                               uint32_t expected_crc32,
                               const struct yi_elf_map *map,
                               struct yi_elf_plan *plan);

/* Validates the plan and entire RAM footprint before writing. On a subsequent
 * read error the buffer may contain partial output; discard it on any error.
 * There is no execution or hardware transfer. */
enum yi_elf_result yi_elf_load(const struct yi_elf_reader *reader,
                               uint32_t expected_crc32,
                               const struct yi_elf_map *map,
                               const struct yi_elf_ram *ram,
                               struct yi_elf_plan *plan);

/* Adapter for fixed 512-byte sectors, return zero only for an exact sector. */
typedef int (*yi_elf_sector_fn)(void *ctx, uint32_t lba, uint8_t *sector);
struct yi_elf_lba {
    yi_elf_sector_fn read_sector;
    void *ctx;
    uint32_t first_lba, sector_count, image_size;
    uint8_t scratch[YI_ELF_SECTOR_SIZE];
};

enum yi_elf_result yi_elf_lba_reader(struct yi_elf_lba *source,
                                     struct yi_elf_reader *reader);

#endif
