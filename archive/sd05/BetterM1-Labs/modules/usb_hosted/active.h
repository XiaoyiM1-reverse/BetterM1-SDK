/* Included by gate.c only. Keep plug interception until board release. */
#include "bsp/m1_usb_session.h"
#include "../cdc_physical/board/board.h"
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
static uint32_t retained[128] __attribute__((aligned(32)));
static uint32_t card_id,card_cap;
static int storage_ok(void) {
    return card_id && card_cap && REG(0xc1594cd0u)==card_id && REG(0xc1594cb8u)==card_cap &&
        !MODE && !G[20] && REG(0xc14010d0u)==1 && REG(0xc1594c4cu) && !REG(0xc1594c48u) &&
        *(volatile uint8_t *)0xc1594cb5u==1 && !*(volatile uint8_t *)0xc1594ca3u &&
        !REG(0xc1513908u) && !REG(0xc14098a0u) && !REG(0xc1574808u) && !REG(0xc15747d4u);
}
static void persist(uint32_t *token) {
    if (*token==LC_RUN_TAG && storage_ok())
        (void)((uint32_t (*)(const char *,const void *,uint32_t))0x290d0u)("\\LCDFAT.BIN",retained,512);
}
static void retain_snapshot(void) {
    if (!storage_ok()) return;
    uint32_t token=LC_RUN_TAG,sum=0;
    retained[0]=0x35474244; retained[1]=1;
    for(unsigned i=0;i<WORDS;i++) retained[2+i]=G[i];
    for(unsigned i=0;i<127;i++) sum+=retained[i];
    retained[127]=0u-sum;
    m1_cpu_drain_write_buffer();
    (void)POST_MARK(persist,&token,4);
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
    card_id=REG(0xc1594cd0u); card_cap=REG(0xc1594cb8u);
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
        branch_event(0xf0); retain_snapshot();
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
#undef G
