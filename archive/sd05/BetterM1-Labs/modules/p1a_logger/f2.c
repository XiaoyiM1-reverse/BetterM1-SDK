/* 3.2-f2 only. Standalone adaptation of usb_gate/gate.c and
 * usb_hosted/{diagnostic,active}.h. No loader API, mailbox or card writes. */
#include <stdint.h>
#include "core/m1_cpu.h"
#include "bsp/m1_usb_session.h"
#include "../cdc_physical/board/board.h"
#define LC_RUN_TAG 0x4c4f4731u
volatile uint32_t gate_report[106]={0x33475355u,LC_RUN_TAG,[63]=0x524b4c43u};
#define REG(a) (*(volatile uint32_t *)(a))
#define MODE REG(0xc146184cu)
#define PLUG 0xb1c40u
#define UNPLUG 0xb1cc8u
#define OLD 0xe92d4010u
#define DELAY ((int (*)(uint32_t))0x1967ecu)
#define TICK REG(0x415ca5b4u)
#define POST_MARK ((int (*)(void (*)(uint32_t *),const uint32_t *,uint32_t))0x26c8cu)
static volatile uint32_t acknowledgement[2];
static int pending_mark;
static _Noreturn void retain_image(void) {
    gate_report[50]=M1_USB_RETAIN;
    for (;;) (void)DELAY(1000);
}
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
    pending_mark=1;
    for (unsigned i=0;i<200;i++) {
        if (MODE) { gate_report[20]=MODE; return 0; }
        if (acknowledgement[index]) {
            pending_mark=0;
            row[2]=TICK; row[3]=1;
            return 1;
        }
        row[4]++;
        if (DELAY(1)) return 0;
    }
    return 0;
}
extern int active_release(void);
extern int active_echo(void);
static uint32_t expected_p, expected_u;
#define G gate_report
/* One task writes. Preserve the first 20 and rolling last 12 events. */
void branch_event(unsigned id) {
    volatile uint8_t *b=(volatile uint8_t *)(G+86);
    if (b[3]==id) return;
    b[3]=(uint8_t)id;
    if (b[0]<32) { b[4+b[0]]=(uint8_t)id; ++b[0]; }
    else {
        b[1]=1;
        for(unsigned i=24;i<35;i++) b[i]=b[i+1];
        b[35]=(uint8_t)id;
    }
}
static void first_error(unsigned code) {
    volatile uint8_t *b=(volatile uint8_t *)(G+86);
    if (!b[2]) b[2]=(uint8_t)code;
}
/* Trace pre-claim observations only; never count our own clock writes. */
static void trace_clock(uint32_t value,uint32_t tick) {
    if (!G[74]) G[64]=value;
    else if (G[75]!=value && ++G[67]==1) { G[65]=value; G[66]=tick; }
    G[75]=value; ++G[74];
    uint32_t kind=value==UINT32_MAX ? 8u : ((value&0x3eu)?1u:0u) |
        ((value&0x40u)?2u:0u) | ((value&~0x7eu)?4u:0u);
    if (value && !(G[73]&14u)) G[71]=value;
    G[73]|=kind;
}
int active_owner_ok(void) {
    uint32_t f=0, mode=MODE;
    if (mode) { G[20]=mode; f|=1; }
    if (REG(0xc159c314u)) f|=4;
    if (REG(0xc15cb3a8u)!=0xffffffffu || REG(0xc15cb7b4u)) f|=8;
    if (REG(0xc14de474u)!=0x22800000u) f|=64;
    else {
        if (REG(0x22800028u)&(1u<<20)) f|=16;
        if (REG(0x22800008u)&(1u<<20)) f|=32;
    }
    if (REG(0x40000000u+PLUG)!=expected_p || REG(0x40000000u+UNPLUG)!=expected_u) f|=128;
    if ((m1_cpu_read_cpsr()&255u)!=0x13u) f|=256;
    unsigned index=G[50]==M1_USB_WAIT_PLUG?16:G[50]==M1_USB_PLUG?17:23;
    G[index]|=f;
    return !(G[16]|G[17]|G[23]);
}
static void run_session(uint32_t p,uint32_t u) {
    expected_p=p; expected_u=u;
    branch_event(1);
    G[50]=M1_USB_WAIT_PLUG;
    trace_clock(REG(0x300b0000u),TICK);
    if (!active_owner_ok()) { G[12]=11; return; }
    while (!G[6] && G[13]<2000) {
        ++G[13];
        if (DELAY(10)) { G[12]=3; return; }
        if (G[6]) break;
        trace_clock(REG(0x300b0000u),TICK);
        if (!active_owner_ok()) { G[12]=11; return; }
    }
    if (!G[6]) { G[12]=6; return; }
    G[50]=M1_USB_PLUG; G[21]=TICK;
    branch_event(2);
    trace_clock(G[68],G[69]);
    trace_clock(REG(0x300b0000u),TICK);
    branch_event(G[73]&12u?0x1f:G[75]==0x7e?0x13:G[75]?0x12:G[73]?0x11:0x10);
    if (!active_owner_ok()) { G[12]=11; return; }
    if (G[7] || !G[14] || G[6]!=1) { G[12]=7; return; }
    if (!heartbeat(1)) { G[12]=8; return; }
    /* Three tick intervals since first idle observation. Never count samples
       as elapsed time. A second deadline and poll cap cover stalled clocks. */
    uint32_t since=0, streak=0,retries=0;
    G[77]=TICK; G[79]=REG(0x22810054u);
    for (unsigned i=0;i<100;++i) {
        uint32_t t=TICK;
        G[81]=(uint32_t)DELAY(1);
        uint32_t now=TICK, timer=REG(0x22810054u);
        G[78]=now; G[80]=timer;
        if (G[81]) {
            branch_event(0x14);
            if (++retries>=3) { G[12]=15; return; }
            G[76]=G[84]=0; continue;
        }
        if (now==t) { ++G[82]; if (++streak>G[83]) G[83]=streak; }
        else streak=0;
        trace_clock(REG(0x300b0000u),now);
        if (!active_owner_ok()) { G[12]=11; return; }
        if (!G[14] || G[7] || G[6]!=1) { G[12]=7; return; }
        if (G[73]&12u) break;
        if (G[79]>=12000000u || timer>=12000000u) { G[12]=10; return; }
        uint32_t dt=timer>=G[79]?timer-G[79]:12000000u-G[79]+timer;
        if (now-G[77]>=200u || dt>=2400000u) break;
        if (G[75]) {
            if (G[76]) ++G[85];
            G[76]=G[84]=0;
        } else {
            if (!G[76]) since=now;
            ++G[76]; G[84]=now-since;
            if (G[84]>=(G[85]?10u:3u) && dt) break;
        }
    }
    G[70]=REG(0x300b0000u); trace_clock(G[70],TICK);
    if (G[85]) branch_event(0x15);
    if ((G[73]&12u) || !G[76] || G[70] || G[85]>1 || (G[85] && G[84]<10)) {
        G[17]|=2; G[12]=11; return;
    }
    if (G[84]<3 || G[80]==G[79] || G[78]-G[77]>=200u ||
        (G[80]+12000000u-G[79])%12000000u>=2400000u) { G[12]=10; return; }
    if (!active_owner_ok()) { G[12]=11; return; }
    G[71]=0;
    if (G[7] || !G[14] || G[6]!=1) { G[12]=7; return; }
    G[50]=M1_USB_PREPARE;
    branch_event(0x16);
    if (!board_prepare()) G[12]=12;
    else {
        G[51]=(uint32_t)active_echo();
        if (G[51]) G[12]=13;
    }
    if (G[12]) first_error(G[12]);
    if (!G[62]) {
        G[50]=M1_USB_RELEASE;
        if (!active_release()) G[62]=M1_USB_RELEASE_FAILED;
    }
    G[19]=TICK;
    if (G[62]) {
        first_error(14);
        G[50]=M1_USB_RETAIN; G[12]=14;
        branch_event(0xf0);
        /* Keep image and gate resident; yield instead of spinning on failure. */
        for (;;) (void)DELAY(1000);
    }
    G[50]=M1_USB_RELEASED;
}
static void observe_host(uint32_t p,uint32_t u) {
    run_session(p,u);
    if (G[12]) first_error(G[12]);
    branch_event(G[12]?0xe1:0xe0);
    G[72]=REG(0x300b0000u);
    G[19]=TICK;
}
extern void gate_plug(void), gate_unplug(void);
__asm__(".text\n.global gate_plug\ngate_plug:\n push {r0-r3,r12,lr}\n ldr r0,=gate_report\n"
         " ldr r1,=0xc146184c\n ldr r1,[r1]\n cmp r1,#0\n bne 1f\n"
         " ldr r2,[r0,#24]\n cmp r2,#0\n bne 3f\n"
         " ldr r2,=0x300b0000\n ldr r2,[r2]\n str r2,[r0,#272]\n"
         " ldr r2,=0x415ca5b4\n ldr r2,[r2]\n str r2,[r0,#276]\n3:\n"
        " ldr r2,[r0,#24]\n add r2,r2,#1\n str r2,[r0,#24]\n mov r2,#1\n str r2,[r0,#56]\n"
        " pop {r0-r3,r12,lr}\n bx lr\n"
        "1: pop {r0-r3,r12,lr}\n push {r4,lr}\n ldr pc,=0xb1c44\n"
        ".global gate_unplug\ngate_unplug:\n push {r0-r3,r12,lr}\n ldr r0,=gate_report\n"
        " ldr r1,=0xc146184c\n ldr r1,[r1]\n cmp r1,#0\n bne 2f\n"
        " ldr r2,[r0,#56]\n cmp r2,#0\n beq 2f\n"
        " ldr r2,[r0,#28]\n add r2,r2,#1\n str r2,[r0,#28]\n mov r2,#0\n str r2,[r0,#56]\n"
        " pop {r0-r3,r12,lr}\n bx lr\n"
        "2: pop {r0-r3,r12,lr}\n push {r4,lr}\n ldr pc,=0xb1ccc\n .ltorg\n");

static uint32_t branch(uint32_t from, uintptr_t to) {
    return 0xea000000u | (((to-from-8u)>>2)&0xffffffu);
}
static void sync_text(uint32_t a) {
    uint32_t alias=a+0xc0000000u;
    m1_cpu_drain_write_buffer();
    __asm__ volatile ("mcr p15,0,%0,c7,c6,1\n mcr p15,0,%1,c7,c6,1\n"
                      "mcr p15,0,%2,c7,c5,0" :: "r"(a),"r"(alias),"r"(0u) : "memory");
}
int gate_attached(void) { return gate_report[14] && !gate_report[7] && !MODE; }
int main(void) {
    uintptr_t sp;
    __asm__ volatile("mov %0,sp":"=r"(sp));
    if (sp<0x415f2000u || sp>0x415f4000u || (sp&7u) ||
        (m1_cpu_read_cpsr()&255u)!=0x13u) return -1;
    gate_report[2]=sp;
    gate_report[3]=MODE;
    if (MODE || !heartbeat(0)) {
        gate_report[12]=5;
        if (pending_mark) retain_image();
        return -(int)gate_report[12];
    }
    uint32_t p=branch(PLUG,(uintptr_t)gate_plug), u=branch(UNPLUG,(uintptr_t)gate_unplug);
    m1_irq_state_t saved=m1_cpu_interrupt_save(M1_INTERRUPT_ALL);
    gate_report[4]=REG(0x40000000u+PLUG);
    gate_report[5]=REG(0x40000000u+UNPLUG);
    if (gate_report[3] || MODE || gate_report[4]!=OLD || gate_report[5]!=OLD) {
        gate_report[12]=1;
        m1_cpu_interrupt_restore(saved);
        return -(int)gate_report[12];
    }
    REG(0x40000000u+PLUG)=p;
    REG(0x40000000u+UNPLUG)=u;
    sync_text(PLUG); sync_text(UNPLUG);
    gate_report[8]=1;
    m1_cpu_interrupt_restore(saved);
    /* Allow OEM IRQs and scheduling. This is a count of delay calls, not ms. */
    observe_host(p,u);
    saved=m1_cpu_interrupt_save(M1_INTERRUPT_ALL);
    /* No overwrite of unrelated text changes. Remove any hooks still ours. */
    if (REG(0x40000000u+PLUG)==p) { REG(0x40000000u+PLUG)=OLD; sync_text(PLUG); }
    if (REG(0x40000000u+UNPLUG)==u) { REG(0x40000000u+UNPLUG)=OLD; sync_text(UNPLUG); }
    gate_report[10]=REG(0x40000000u+PLUG);
    gate_report[11]=REG(0x40000000u+UNPLUG);
    if (gate_report[10]!=OLD || gate_report[11]!=OLD) gate_report[12]=4;
    gate_report[9]=MODE;
    if (gate_report[9] && !gate_report[12]) gate_report[12]=2;
    m1_cpu_interrupt_restore(saved);
    gate_report[15]=m1_cpu_read_cpsr()&255u;
    if (pending_mark || gate_report[10]!=OLD || gate_report[11]!=OLD) retain_image();
    return -(int)gate_report[12];
}
