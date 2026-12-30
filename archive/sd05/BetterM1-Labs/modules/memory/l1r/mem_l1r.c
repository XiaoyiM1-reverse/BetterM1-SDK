/* MEM-L1R: fixed Alpha2 slot. Clock and scheduling are simulator-only. */
#include <bsp/m1_memory.h>
#include <bsp/m1_sd_config.h>
#include <stdint.h>

#define UNC(x) ((uintptr_t)(x) + 0x40000000u)
#define RAM(x) ((volatile uint32_t *)UNC(x))
#define REG(x) (*(volatile const uint32_t *)(uintptr_t)(x))
enum { BYTES=65536, PAGE=4096, PAGES=BYTES/PAGE, WORDS=PAGE/4, RWORDS=96 };
enum { MAGIC=0x524c4d59, GUARD=0x59a13e65, STACK=0x6c31736b, SIM=0x53494d31,
       SEED=0x4d314c31, STEP=10000, TARGET=SECONDS*1000, LAST=TARGET/STEP };
enum { F_WORD=1, F_CRC=2, F_DATA_GUARD=4, F_STACK=8, F_CONTEXT=16,
       F_TIME=32, F_GATE=64, F_STOP=128 };
_Static_assert(SECONDS==60 || SECONDS==300, "invalid profile");
extern char __state_start[], __stack_low[], __stack_start[], __stack_end[];
extern char __guard_before[], __guard_after[], __isolated_start[], __image_end[];
extern void mem_l1_enter(volatile uint32_t *, uintptr_t);
extern uint32_t mem_l1r_yield(uint32_t round);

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

static uint32_t next(uint32_t seed)
{
    return seed*1664525u+1013904223u;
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

static void check_guards(volatile uint32_t *r)
{
    guards(r,UNC(__guard_before),UNC(__guard_after),F_DATA_GUARD);
    guards(r,UNC(__stack_low),UNC(__stack_end),F_STACK);
}

static int ready(void)
{
    return REG(0xc14010d0u)==1 && !REG(0xc146184cu) && !REG(0xc1513908u) &&
           !REG(0xc14098a0u) && !(REG(M1_SD_SYS_REG)&3u);
}

static void verify(volatile uint32_t *r, const volatile uint32_t *d)
{
    uint32_t seed=SEED;
    for (unsigned i=24; i<56; ++i) r[i]=0;
    for (unsigned page=0; page<PAGES; ++page) {
        uint32_t actual=~0u, expected=~0u;
        for (unsigned i=page*WORDS; i<(page+1u)*WORDS; ++i) {
            uint32_t got=d[i];
            seed=next(seed);
            if (!i) r[14]=got;
            if (i==BYTES/4-1) r[15]=got;
            if (got!=seed && !(r[5]&F_WORD)) {
                r[5]|=F_WORD; r[7]=i*4u; r[16]=seed; r[17]=got;
                r[23]=(uintptr_t)&d[i];
            }
            actual=crcword(actual,got); expected=crcword(expected,seed);
        }
        r[24+page]=~actual; r[40+page]=~expected;
        if (actual!=expected) { r[5]|=F_CRC; r[19]|=1u<<page; }
        ++r[13];
        check_guards(r);
        if (r[5]) return;
    }
    ++r[18];
}

void mem_l1_run(volatile uint32_t *r)
{
    volatile uint32_t *d=RAM(__isolated_start);
    uintptr_t sp;
    __asm__ volatile("mov %0,sp":"=r"(sp));
    r[56]=sp;
    if (sp<UNC(__stack_start) || sp>=UNC(__stack_end) || (sp&7u)) {
        r[5]|=F_STACK; return;
    }
    uint32_t seed=SEED;
    for (unsigned i=0; i<BYTES/4; ++i) {
        seed=next(seed);
        d[i]=seed;
    }
    r[93]=BYTES/4;
    for (unsigned round=0; round<=LAST && !r[5]; ++round) {
        r[59]=round;
        uint32_t ms=mem_l1r_yield(round);
        r[60]=ms;
        if (ms==UINT32_MAX) { r[5]|=F_STOP; return; }
        if (ms!=round*STEP) { r[5]|=F_TIME; return; }
        if (!ready()) { r[5]|=F_GATE; return; }
        r[61+round]=ms;
        r[6]=round;
        r[14]=r[15]=0;
        verify(r,d);
    }
}

uint32_t yl_entry(uint32_t cpsr)
{
    volatile uint32_t *r=RAM(__state_start);
    uint32_t size=(uintptr_t)__image_end-M1_MEM_PLUS_BASE, alias, sum=0, now;
    if (mem_l1r_yield(UINT32_MAX)!=SIM) return 0;
    if ((cpsr&0x3fu)!=0x13u || r[0] || !ready()) return 0;
    if (!m1_mem_owned((uintptr_t)__isolated_start,BYTES,M1_MEM_PLUS_BASE,size) ||
        !m1_mem_uncached((uintptr_t)__isolated_start,BYTES,&alias) ||
        !m1_mem_in_plus(M1_MEM_PLUS_BASE,size)) return 0;
    for (unsigned i=0; i<size; i+=4) sum+=REG(UNC(M1_MEM_PLUS_BASE)+i);
    if (sum || REG(UNC(M1_MEM_PLUS_BASE)+8u)!=size) return 0;
    r[0]=MAGIC; r[1]=1; r[2]=alias; r[3]=BYTES; r[4]=PAGE;
    r[7]=~0u; r[20]=cpsr; r[22]=size;
    r[57]=TARGET; r[58]=STEP; r[92]=SIM;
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
    check_guards(r);
    if (!r[11] || r[11]>=8192u) r[5]|=F_STACK;
    if (r[8]!=r[10] || r[9]!=UNC(__stack_end) || ((cpsr^now)&255u)) r[5]|=F_CONTEXT;
    for (unsigned i=0; i<RWORDS-1; ++i) sum+=r[i];
    r[RWORDS-1]=0u-sum;
    if (!ready()) return 0;
    return ((uint32_t (*)(const char *,const volatile void *,uint32_t))0x290d0u)
           ("\\YILOG\\YLMEMLR.BIN",r,RWORDS*4)==1 && !r[5];
}
