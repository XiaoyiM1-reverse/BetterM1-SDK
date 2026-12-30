#include "board.h"
#if defined(M1_F2_ONESHOT)
/* Experimental, non-returning once clocks have changed. f2 only. */
#define REG(a) (*(volatile uint32_t *)(uintptr_t)(a))
#define CLOCK REG(0x300b0000u)
#define CTRL REG(0x22810050u)
#define COUNT REG(0x22810054u)
#define USB(off) REG(0x21000000u+(off))
static uint32_t control,last,ms,frac,stuck;
static bool broken;
static uint32_t step(void) {
    uint32_t t=COUNT;
    if (t>=12000000u || CTRL!=control || (t==last && ++stuck>100000u)) {
        broken=true;
        return 0;
    }
    if (t!=last) stuck=0;
    uint32_t dt=t>=last?t-last:12000000u-last+t;
    last=t;
    frac+=dt;
    ms+=frac/12000u;
    frac%=12000u;
    return dt;
}
uint32_t tusb_time_millis_api(void) {
    step();
    return broken?0x70000000u:ms;
}
bool board_clock_ok(void) { return !broken; }
static bool wait_ticks(uint32_t n) {
    step(); /* do not charge earlier setup time to this settling interval */
    for(unsigned i=0;i<200000u && !broken;i++) {
        uint32_t dt=step();
        if(dt>=n) return true;
        n-=dt;
    }
    return false;
}
static bool idle(void) {
    return REG(0xc14010d0u)==1 && !REG(0xc146184cu) && !REG(0xc1513908u) &&
        !REG(0xc14098a0u) && !REG(0xc1574808u) && !REG(0xc15747d4u) &&
        !(CLOCK&0x40u);
}
__attribute__((noreturn)) void board_finish(void) {
    /* Terminal session. Never resume an OEM stack with changed controller state. */
    for (;;) __asm__ volatile("nop");
}
bool board_prepare(void) {
    uint32_t prev;
    __asm__ volatile("mrs %0,cpsr":"=r"(prev));
    control=CTRL; last=COUNT;
    if ((prev&255)!=0x13 || (control!=0xb71b0050u && control!=0xb71b0010u) ||
        last>=12000000u || !idle() || !wait_ticks(1200)) return false;
    __asm__ volatile("msr cpsr_c,%0"::"r"(prev|0xc0u):"memory");
#ifdef CDC_GATE
    extern int gate_attached(void);
    if (!gate_attached()) {
        __asm__ volatile("msr cpsr_c,%0"::"r"(prev):"memory");
        return false;
    }
#endif
    if (!idle() || !wait_ticks(1200)) {
        __asm__ volatile("msr cpsr_c,%0"::"r"(prev):"memory");
        return false;
    }
    /* 3.2-f2 2ec6e4..2ec798, without the OEM event object or IRQ registration. */
    REG(0x300021b0u)|=0x1110u;
    REG(0x30089080u)|=1u;
    REG(0x30002260u)|=0x11u;
    REG(0x300022a4u)|=0x10000u;
    REG(0x300b0038u)|=2u;
    REG(0x300b0038u)|=1u;
    REG(0x30002270u)|=1u;
    CLOCK|=8u; CLOCK|=16u; CLOCK|=32u; CLOCK|=4u; CLOCK|=2u; CLOCK|=64u;
    if (!wait_ticks(24000) || (CLOCK&0x7eu)!=0x7eu) board_finish();
    if (USB(0x100)==0xffffffffu || (USB(0x100)&0x20u)) board_finish();
    for(unsigned i=0;i<5;i++) if(USB(0x300+8*i)&1u) board_finish();
    USB(0x114)|=1u;
    USB(0x100)=(USB(0x100)&~4u)|16u;
    if(!wait_ticks(24000) || (USB(0x100)&16u)) board_finish();
    USB(0x114)|=1u;
    return true;
}
#ifdef CDC_GATE
int board_claim(void) { return board_prepare(); }
#endif
#else
bool board_prepare(void) { return false; }
uint32_t tusb_time_millis_api(void) { return 0; }
bool board_clock_ok(void) { return false; }
void board_finish(void) {}
#endif
