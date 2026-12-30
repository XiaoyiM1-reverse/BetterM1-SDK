/* 3.2-f2 only. Callback and mailbox live in the resident ELF, not on the task stack. */
#define TICK REG(0x415ca5b4u)
#define POST_MARK ((int (*)(void (*)(uint32_t *),const uint32_t *,uint32_t))0x26c8cu)
static volatile uint32_t acknowledgement[2];
static void mark(uint32_t *arg) {
    uint32_t token=*arg;
    if (token==(LC_RUN_TAG ^ 0x13579bdfu)) acknowledgement[0]=1;
    if (token==(LC_RUN_TAG ^ 0x2468ace0u)) acknowledgement[1]=1;
}
static int heartbeat(unsigned index) {
    volatile uint32_t *row=gate_report+24+index*5;
    uint32_t token=LC_RUN_TAG ^ (index ? 0x2468ace0u : 0x13579bdfu);
    row[0]=TICK;
    row[1]=(uint32_t)POST_MARK(mark,&token,4);
    if (row[1]) return 0;
    for (unsigned i=0;i<200;i++) {
        if (MODE) { gate_report[20]=MODE; return 0; }
        if (acknowledgement[index]) {
            row[2]=TICK; row[3]=1;
            return 1;
        }
        row[4]++;
        if (DELAY(1)) return 0;
    }
    return 0;
}
#ifdef HOSTED_ACTIVE
#include "active.h"
#else
static void snapshot(unsigned offset) {
    volatile uint32_t *r=gate_report+offset;
    r[0]=TICK; r[1]=MODE; r[2]=REG(0x22810050u); r[3]=REG(0x22810054u);
    r[4]=REG(0x300b0000u); /* already sampled by f2 CDC admission */
    r[5]=REG(0xc1513908u); r[6]=REG(0xc14098a0u);
    r[7]=m1_cpu_read_cpsr()&255u;
    if (r[1]) gate_report[20]=r[1];
}
#ifdef HOSTED_OWNER
#include "owner.h"
#else
static void observe_host(uint32_t p,uint32_t u) {
    snapshot(34);
    for(unsigned i=0;i<2000u && !gate_report[6];i++) {
        uint32_t mode=MODE;
        if (mode) { gate_report[20]=mode; gate_report[12]=2; return; }
        gate_report[13]++;
        if (DELAY(10)) { gate_report[12]=3; return; }
    }
    if (!gate_report[6]) { gate_report[12]=6; return; }
    snapshot(42);
    if (gate_report[7] || !gate_report[14] || gate_report[20]) {gate_report[12]=7;return;}
    if (!heartbeat(1)) { gate_report[12]=8; return; }
    /* Keep observing after the callback. No OPEN/STOP or controller access. */
    for(unsigned i=0;i<100;i++) {
        if (DELAY(1)) {gate_report[12]=3;return;}
        gate_report[18]++;
        uint32_t mode=MODE;
        if (mode) {gate_report[20]=mode;gate_report[12]=2;return;}
        if (gate_report[7] || !gate_report[14] || gate_report[6]!=1) {gate_report[12]=7;return;}
        if (REG(0x40000000u+PLUG)!=p || REG(0x40000000u+UNPLUG)!=u) {gate_report[12]=9;return;}
    }
    snapshot(50);
    gate_report[19]=TICK;
    gate_report[21]=0x1fu; /* unknown: producers, IRQ, DMA, ownership, recovery */
    if (gate_report[50]==gate_report[42] || gate_report[41]!=0x13 ||
        gate_report[49]!=0x13 || gate_report[57]!=0x13) gate_report[12]=10;
}
#endif
#endif
