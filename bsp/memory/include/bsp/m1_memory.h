#ifndef BSP_M1_MEMORY_H
#define BSP_M1_MEMORY_H

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Physical offsets, exclusive ends. These describe layout, not permissions. */
#define M1_MEM_HEAP_BASE  0x015d7ba0u
#define M1_MEM_SAFE_BASE  0x015d8000u
#define M1_MEM_PLUS_BASE  0x015da000u
#define M1_MEM_PLUS_END   0x016d7000u
#define M1_MEM_PLUS_SIZE  (M1_MEM_PLUS_END - M1_MEM_PLUS_BASE)
#define M1_MEM_HEAP_END   0x016d7ba0u
#define M1_MEM_RTOS_END   0x018120a0u

typedef enum {
    M1_MEM_INVALID,
    M1_MEM_OTHER,
    M1_MEM_HEAP_HEAD,
    M1_MEM_SAFE,
    M1_MEM_PLUS,
    M1_MEM_HEAP_TAIL,
    M1_MEM_RTOS,
    M1_MEM_MIXED
} m1_mem_region_t;

/* Inputs are CPU addresses and nonzero byte lengths, not arbitrary physical
 * offsets. Conversion leaves *out unchanged on failure. No cache operations. */
bool m1_mem_normalize(uint32_t addr, uint32_t size, uint32_t *out);
bool m1_mem_cached(uint32_t addr, uint32_t size, uint32_t *out);
bool m1_mem_uncached(uint32_t addr, uint32_t size, uint32_t *out);
m1_mem_region_t m1_mem_region(uint32_t addr, uint32_t size);
bool m1_mem_in_plus(uint32_t addr, uint32_t size);

/* Invalid ranges are conflicts. Compare physical half-open intervals. */
bool m1_mem_overlaps(uint32_t a, uint32_t asize, uint32_t b, uint32_t bsize);

/* The caller supplies a live, exclusive PLUS allocation, not a file limit.
 * Checks containment only; this neither acquires a lease nor permits execution. */
bool m1_mem_owned(uint32_t addr, uint32_t size, uint32_t grant_addr, uint32_t grant_size);

#ifdef __cplusplus
}
#endif
#endif
