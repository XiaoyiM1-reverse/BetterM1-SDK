#include "module_abi.h"
#ifdef HOSTED_ACTIVE
#define BUF 0x415ee000u
#else
#define BUF 0x415e5000u
#endif
#ifdef HOSTED_ACTIVE
#define WORDS 106u
#elif defined(HOSTED_OWNER)
#define WORDS 63u
#elif defined(HOSTED_DIAG)
#define WORDS 60u
#else
#define WORDS 20u
#endif
#ifdef HOST_REPORT
extern int __real_d_fat_run(uint32_t *);
int __wrap_d_fat_run(uint32_t *r) {
    int rc=__real_d_fat_run(r);
    if (r[33]) for (unsigned i=0;i<WORDS;++i) {
        if (i>=104) { r[53+i-104]=((volatile const uint32_t *)BUF)[i]; continue; }
        if (i>=77 && i<86) continue; /* v3 normal report: replace settle detail */
        unsigned j=i<63 ? 64+i : i<77 ? 36+i-63 : i>=95 ? 55+i-95 :
                   i<88 ? 14+i-86 : i<92 ? 20+i-88 : 50+i-92;
        r[j]=((volatile const uint32_t *)BUF)[i];
    }
    if (*(volatile const uint32_t *)0xc146184cu) r[3]=1;
#ifdef HOSTED_DIAG
    if (r[33] && (r[64+20] || r[64+9])) r[3]=1;
#endif
    return rc;
}
#else
#include "core/m1_cpu.h"
#define REG(a) (*(volatile uint32_t *)(a))
#define MODE REG(0xc146184cu)
#define PLUG 0xb1c40u
#define UNPLUG 0xb1cc8u
#define OLD 0xe92d4010u
#define DELAY ((int (*)(uint32_t))0x1967ecu)
#ifdef HOSTED_ACTIVE
__attribute__((section(".gate_report")))
volatile uint32_t gate_report[WORDS]={0x33475355u,LC_RUN_TAG,[63]=0x524b4c43u};
#else
volatile uint32_t gate_report[WORDS]={0x31475355u,LC_RUN_TAG};
#endif
static volatile unsigned entered;
#ifdef HOSTED_DIAG
#include "../usb_hosted/diagnostic.h"
#endif
extern void gate_plug(void), gate_unplug(void);
/* Original prologue is replayed verbatim on the pass-through route. */
__asm__(".text\n.global probe\nprobe:\n mov r1, sp\n ldr r2, =0x415f4000\n"
        " cmp r1,r2\n mvnne r0,#0\n bxne lr\n b gate_run\n"
        ".global gate_plug\ngate_plug:\n push {r0-r3,r12,lr}\n ldr r0,=gate_report\n"
         " ldr r1,=0xc146184c\n ldr r1,[r1]\n cmp r1,#0\n bne 1f\n"
#ifdef HOSTED_ACTIVE
         " ldr r2,[r0,#24]\n cmp r2,#0\n bne 3f\n"
         " ldr r2,=0x300b0000\n ldr r2,[r2]\n str r2,[r0,#272]\n"
         " ldr r2,=0x415ca5b4\n ldr r2,[r2]\n str r2,[r0,#276]\n3:\n"
#endif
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
#ifdef CDC_GATE
extern int board_claim(void);
int gate_attached(void) { return gate_report[14] && !gate_report[7] && !MODE; }
#endif
int32_t gate_run(const struct yl_api *api, uintptr_t sp) {
    if (api->version!=YL_ABI || api->size!=sizeof *api || entered++ ||
#if !defined(CDC_GATE) || defined(HOSTED_ACTIVE)
        (uintptr_t)gate_report!=BUF ||
#endif
        (m1_cpu_read_cpsr()&255u)!=0x13u) return -1;
    gate_report[2]=sp;
    gate_report[3]=MODE;
#ifdef HOSTED_DIAG
#ifndef HOSTED_ACTIVE
    gate_report[16]=0x31444855u;
    gate_report[17]=TICK;
#endif
    if (MODE || !heartbeat(0)) { gate_report[12]=5; return 0x454c4601; }
#endif
    uint32_t p=branch(PLUG,(uintptr_t)gate_plug), u=branch(UNPLUG,(uintptr_t)gate_unplug);
    m1_irq_state_t saved=m1_cpu_interrupt_save(M1_INTERRUPT_ALL);
    gate_report[4]=REG(0x40000000u+PLUG);
    gate_report[5]=REG(0x40000000u+UNPLUG);
    if (gate_report[3] || MODE || gate_report[4]!=OLD || gate_report[5]!=OLD) {
        gate_report[12]=1;
        m1_cpu_interrupt_restore(saved);
        return 0x454c4601;
    }
    REG(0x40000000u+PLUG)=p;
    REG(0x40000000u+UNPLUG)=u;
    sync_text(PLUG); sync_text(UNPLUG);
    gate_report[8]=1;
    m1_cpu_interrupt_restore(saved);
    /* Allow OEM IRQs and scheduling. This is a count of delay calls, not ms. */
#ifdef HOSTED_DIAG
    observe_host(p,u);
#elif defined(CDC_GATE)
    for (unsigned i=0;i<2000u;++i) {
#else
    for (unsigned i=0;i<450u;++i) {
#endif
#ifndef HOSTED_DIAG
        if ((gate_report[9]=MODE)!=0) { gate_report[12]=2; break; }
        if (gate_report[7]) break;
#ifdef CDC_GATE
        if (gate_report[6]) {
            if (gate_attached() && REG(0x40000000u+PLUG)==p &&
                REG(0x40000000u+UNPLUG)==u && board_claim()) return 0;
            break;
        }
#endif
        ++gate_report[13];
        if (DELAY(10)) { gate_report[12]=3; break; }
    }
#endif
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
    return 0x454c4601;
}
#endif
