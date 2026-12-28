#include <bsp/m1_memory.h>

#define LOW_SIZE      0x10000000u
#define HIGH_SIZE     0x20000000u
#define UNCACHED_BASE 0x40000000u
#define CACHED_BASE   0xc0000000u

bool m1_mem_normalize(uint32_t addr, uint32_t size, uint32_t *out)
{
    uint32_t limit = HIGH_SIZE;
    if (addr < LOW_SIZE) {
        limit = LOW_SIZE;
    } else if (addr >= CACHED_BASE) {
        addr -= CACHED_BASE;
    } else if (addr >= UNCACHED_BASE) {
        addr -= UNCACHED_BASE;
    } else {
        return false;
    }
    if (!out || !size || addr >= limit || size > limit - addr) {
        return false;
    }
    *out = addr;
    return true;
}

bool m1_mem_cached(uint32_t addr, uint32_t size, uint32_t *out)
{
    if (!m1_mem_normalize(addr, size, out)) return false;
    *out += CACHED_BASE;
    return true;
}

bool m1_mem_uncached(uint32_t addr, uint32_t size, uint32_t *out)
{
    if (!m1_mem_normalize(addr, size, out)) return false;
    *out += UNCACHED_BASE;
    return true;
}

m1_mem_region_t m1_mem_region(uint32_t addr, uint32_t size)
{
    static const struct {
        uint32_t end;
        m1_mem_region_t region;
    } regions[] = {
        { M1_MEM_HEAP_BASE, M1_MEM_OTHER },
        { M1_MEM_SAFE_BASE, M1_MEM_HEAP_HEAD },
        { M1_MEM_PLUS_BASE, M1_MEM_SAFE },
        { M1_MEM_PLUS_END,  M1_MEM_PLUS },
        { M1_MEM_HEAP_END,  M1_MEM_HEAP_TAIL },
        { M1_MEM_RTOS_END,  M1_MEM_RTOS }
    };
    uint32_t p;
    if (!m1_mem_normalize(addr, size, &p)) return M1_MEM_INVALID;
    for (unsigned i = 0; i < sizeof regions / sizeof regions[0]; ++i) {
        if (p < regions[i].end) {
            return p + size <= regions[i].end ? regions[i].region : M1_MEM_MIXED;
        }
    }
    return M1_MEM_OTHER;
}

bool m1_mem_in_plus(uint32_t addr, uint32_t size)
{
    return m1_mem_region(addr, size) == M1_MEM_PLUS;
}

bool m1_mem_overlaps(uint32_t a, uint32_t asize, uint32_t b, uint32_t bsize)
{
    uint32_t pa, pb;
    if (!m1_mem_normalize(a, asize, &pa) || !m1_mem_normalize(b, bsize, &pb)) {
        return true;
    }
    /* Both ends are bounded by HIGH_SIZE after normalization. */
    return pa < pb + bsize && pb < pa + asize;
}

bool m1_mem_owned(uint32_t addr, uint32_t size, uint32_t grant_addr, uint32_t grant_size)
{
    uint32_t p, grant;
    return m1_mem_normalize(grant_addr, grant_size, &grant) &&
           grant >= M1_MEM_PLUS_BASE && grant + grant_size <= M1_MEM_PLUS_END &&
           m1_mem_normalize(addr, size, &p) &&
           p >= grant && p + size <= grant + grant_size;
}
