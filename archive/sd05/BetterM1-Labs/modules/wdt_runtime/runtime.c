/* 3.2-f2 only. Build twice: hosted report adapter and ARM guest. */
#include "module_abi.h"
#define SHARED 0x415e5000u
#define WORDS 12
#ifdef HOST_REPORT
extern int __real_d_fat_run(uint32_t *);
int __wrap_d_fat_run(uint32_t *r) {
    int rc=__real_d_fat_run(r);
    if (r[33]) {
        const volatile uint32_t *src=(const volatile uint32_t *)SHARED;
        for (unsigned i=0;i<WORDS;i++) r[64+i]=src[i];
    }
    return rc;
}
#else
#define READ(a) (*(volatile const uint32_t *)(a))
#define CTRL READ(0x22810050u)
#define CLOCK5 READ(0x22810054u)
#define PERIOD 12000000u
#define DLY_TSK ((int (*)(uint32_t))0x1967ecu)
static volatile uint32_t logbuf[WORDS]={0x314c4457,LC_RUN_TAG,MODE,MS};
static volatile uint32_t entered;
/* Capture public-interface SP before any compiler-generated pushes. */
__asm__(".text\n.global probe\nprobe:\n mov r1, sp\n ldr r2, =0x415f4000\n"
        " cmp r1, r2\n mvnne r0, #0\n bxne lr\n b run_guest\n .ltorg\n");
int32_t run_guest(const struct yl_api *api, uintptr_t sp) {
    uint32_t cpsr;
    __asm__ volatile("mrs %0,cpsr":"=r"(cpsr));
    if (sp!=0x415f4000u || (cpsr&255)!=0x13) return -1;
    if (api->version!=YL_ABI || api->size!=sizeof *api || entered++ ||
        (uintptr_t)logbuf!=SHARED || logbuf[1]!=LC_RUN_TAG) return -2;
    logbuf[4]=sp; logbuf[5]=cpsr&255;
#if MODE
    uint32_t control=CTRL, prev=CLOCK5, ticks=0, loops=0, yields=0, stale=0;
    if ((control!=0xb71b0010u && control!=0xb71b0050u) || prev>=PERIOD) return -3;
    logbuf[6]=control; logbuf[7]=prev;
    uint32_t acc=LC_RUN_TAG;
    while (ticks<MS*12000u) {
        for (unsigned i=0;i<32;i++) acc=acc*1664525u+1013904223u;
        __asm__ volatile("":"+r"(acc));
        if (++loops>MS*20000u) return -4;
#if MODE == 2
        if (DLY_TSK(1)) return -5;
        ++yields;
#endif
        uint32_t now=CLOCK5;
        if (now>=PERIOD || CTRL!=control) return -6;
        uint32_t delta=now>=prev ? now-prev : PERIOD-prev+now;
        stale=delta ? 0 : stale+1;
        if (delta>PERIOD/2 || stale>=4096) return -7;
        ticks+=delta; prev=now;
    }
    logbuf[8]=ticks; logbuf[9]=loops; logbuf[10]=yields; logbuf[11]=acc;
#endif
    return 0x454c4601;
}
#endif
