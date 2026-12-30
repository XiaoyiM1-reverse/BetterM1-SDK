#include <bsp/m1_memory.h>
#include <bsp/m1_sd_config.h>
#include <stdint.h>

#define UNC(x) ((uintptr_t)(x) + 0x40000000u)
#define RAM(x) ((volatile uint32_t *)UNC(x))
#define REG(x) (*(volatile const uint32_t *)(uintptr_t)(x))
enum { BYTES=65536, PAGE=4096, PAGES=BYTES/PAGE, WORDS=PAGE/4, RWORDS=96 };
enum { MAGIC=0x314c4d59, GUARD=0x59a13e65, STACK=0x6c31736b, CACHE_UNKNOWN=0 };
enum { F_WORD=1, F_CRC=2, F_DATA_GUARD=4, F_STACK=8, F_CONTEXT=16 };
extern char __state_start[], __stack_low[], __stack_start[], __stack_end[];
extern char __guard_before[], __guard_after[], __isolated_start[], __image_end[];
extern void mem_l1_enter(volatile uint32_t *, uintptr_t);

static uint32_t crcword(uint32_t crc, uint32_t word)
{
    static const uint32_t nibble[16]={
        0,0x1db71064,0x3b6e20c8,0x26d930ac,0x76dc4190,0x6b6b51f4,0x4db26158,0x5005713c,
        0xedb88320,0xf00f9344,0xd6d6a3e8,0xcb61b38c,0x9b64c2b0,0x86d3d2d4,0xa00ae278,0xbdbdf21c
    };
    crc ^= word;
    for (unsigned i=0; i<8; ++i) crc=(crc>>4) ^ nibble[crc&15u];
    return crc;
}

static uint32_t pattern(unsigned pass, unsigned idx, uint32_t *seed)
{
    switch (pass) {
    case 0: return ((uint32_t)UNC(__isolated_start) + 4u*idx) ^ 0x5aa55aa5u;
    case 1: return 0x55aa55aau;
    case 2: return 0xaa55aa55u;
    default: *seed=*seed*1664525u+1013904223u; return *seed;
    }
}

static void guards(volatile uint32_t *r, uintptr_t low, uintptr_t high, uint32_t flag)
{
    for (unsigned i=0; i<16; ++i) {
        uintptr_t addr=(i<8 ? low : high)+4u*(i&7u);
        uint32_t want=(i<8 ? GUARD : ~GUARD)^(i&7u), got=REG(addr);
        if (got!=want) {
            if (!r[5]) { r[23]=addr; r[16]=want; r[17]=got; }
            r[5]|=flag;
            break;
        }
    }
}

static int ready(void)
{
    return REG(0xc14010d0u)==1 && !REG(0xc146184cu) && !REG(0xc1513908u) &&
           !REG(0xc14098a0u) && !(REG(M1_SD_SYS_REG)&3u);
}

/* Each pass completes all writes before reads, to expose cross-address aliasing.
 * Final two bounded sweeps retain the PRNG contents and check every page again. */
void mem_l1_run(volatile uint32_t *r)
{
    volatile uint32_t *d=RAM(__isolated_start);
    uintptr_t sp;
    __asm__ volatile("mov %0,sp":"=r"(sp));
    r[56]=sp;
    if (sp<UNC(__stack_start) || sp>=UNC(__stack_end) || (sp&7u)) {
        r[5]|=F_STACK; return;
    }
    for (unsigned pass=0; pass<6 && !r[5]; ++pass) {
        uint32_t seed=0x4d314c31u;
        unsigned p=pass<4 ? pass : 3;
        if (pass<4) {
            for (unsigned i=0; i<BYTES/4; ++i) d[i]=pattern(p,i,&seed);
            seed=0x4d314c31u;
        }
        r[6]=pass;
        for (unsigned i=24; i<56; ++i) r[i]=0;
        r[14]=d[0]; r[15]=d[BYTES/4-1];
        for (unsigned page=0; page<PAGES; ++page) {
            uint32_t actual=~0u, expected=~0u;
            for (unsigned i=page*WORDS; i<(page+1u)*WORDS; ++i) {
                uint32_t got=d[i], want=pattern(p,i,&seed);
                if (got!=want && !(r[5]&F_WORD)) {
                    r[5]|=F_WORD; r[7]=i*4u; r[16]=want; r[17]=got;
                    r[23]=(uintptr_t)&d[i];
                }
                actual=crcword(actual,got); expected=crcword(expected,want);
            }
            r[24+page]=~actual; r[40+page]=~expected;
            if (actual!=expected) { r[5]|=F_CRC; r[19]|=1u<<page; }
            ++r[13];
            guards(r,UNC(__guard_before),UNC(__guard_after),F_DATA_GUARD);
            guards(r,UNC(__stack_low),UNC(__stack_end),F_STACK);
            if (r[5]) return;
        }
        ++r[18];
    }
}

uint32_t yl_entry(uint32_t cpsr)
{
    volatile uint32_t *r=RAM(__state_start);
    uint32_t size=(uintptr_t)__image_end-M1_MEM_PLUS_BASE, alias, sum=0, now;
    if ((cpsr&0x3fu)!=0x13u || r[0] || !ready()) return 0;
    if (!m1_mem_owned((uintptr_t)__isolated_start,BYTES,M1_MEM_PLUS_BASE,size) ||
        !m1_mem_uncached((uintptr_t)__isolated_start,BYTES,&alias) ||
        !m1_mem_in_plus(M1_MEM_PLUS_BASE,size)) return 0;
    for (unsigned i=0; i<size; i+=4) sum+=REG(0x415da000u+i);
    if (sum || REG(0x415da008u)!=size) return 0;
    r[0]=MAGIC; r[1]=1; r[2]=alias; r[3]=BYTES; r[4]=PAGE;
    r[7]=~0u; r[12]=CACHE_UNKNOWN; r[20]=cpsr; r[22]=size;
    for (unsigned i=0; i<8; ++i) {
        RAM(__guard_before)[i]=RAM(__stack_low)[i]=GUARD^i;
        RAM(__guard_after)[i]=RAM(__stack_end)[i]=~GUARD^i;
    }
    for (unsigned i=0; i<2048; ++i) RAM(__stack_start)[i]=STACK^i;
    mem_l1_enter(r,UNC(__stack_end));
    __asm__ volatile("mrs %0,cpsr":"=r"(now));
    r[21]=now;
    for (unsigned i=0; i<2048; ++i) if (RAM(__stack_start)[i]!=(STACK^i)) {
        r[11]=8192u-i*4u; break;
    }
    guards(r,UNC(__stack_low),UNC(__stack_end),F_STACK);
    guards(r,UNC(__guard_before),UNC(__guard_after),F_DATA_GUARD);
    if (!r[11] || r[11]>=8192u) r[5]|=F_STACK;
    if (r[8]!=r[10] || r[9]!=UNC(__stack_end) || ((cpsr^now)&255u)) r[5]|=F_CONTEXT;
    for (unsigned i=0; i<RWORDS-1; ++i) sum+=r[i];
    r[RWORDS-1]=0u-sum;
    if (!ready()) return 0;
    return ((uint32_t (*)(const char *,const volatile void *,uint32_t))0x290d0u)
           ("\\YILOG\\YLMEML1.BIN",r,RWORDS*4)==1 && !r[5];
}
