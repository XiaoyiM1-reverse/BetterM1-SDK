/* HOSTED-02: observe OEM ownership. Never write the interrupt controller. */
#define IRQ_BASE REG(0xc14de474u)
#define IRQ52 (1u<<20)
#define G gate_report
static void sample_owner(unsigned slot) {
    uint32_t mode=MODE, clk=REG(0x300b0000u), event=REG(0xc159c314u);
    uint32_t handler=REG(0xc15cb3a8u), vector=REG(0xc15cb7b4u);
    uint32_t flags=0;
    if (mode) { G[20]=mode; flags|=1; }
    if (clk&0x40u) flags|=2;
    if (event) flags|=4;
    if (handler==0x2ec9a0u) flags|=8;
    if (IRQ_BASE==0x22800000u) {
        if (REG(0x22800028u)&IRQ52) flags|=16;
        if (REG(0x22800008u)&IRQ52) flags|=32;
    } else flags|=64;
    if (slot==0) { G[58]=handler; G[59]=vector; G[60]=event; }
    if (handler!=G[58] || vector!=G[59] || event!=G[60]) flags|=128;
    if (slot==2) {
        G[61]=handler; G[62]=vector;
        if ((flags & ~G[23]) && !G[22]) G[22]=TICK;
        G[23]|=flags;
    } else G[16+slot]=flags;
}
static void observe_host(uint32_t p,uint32_t u) {
    G[0]=0x32475355u;
    snapshot(34); sample_owner(0);
    for(unsigned i=0;i<2000 && !G[6];++i) {
        if (MODE || G[20]) {G[20]=1; G[12]=2;return;}
        G[13]++;
        if (DELAY(10)) {G[12]=3;return;}
    }
    if (!G[6]) {G[12]=6;return;}
    snapshot(42); sample_owner(1);
    if (G[7] || !G[14] || G[20]) {G[12]=7;return;}
    if (!heartbeat(1)) {G[12]=8;return;}
    G[21]=31; /* no explicit release protocol: preserve host ownership */
    do {
        sample_owner(2);
        if (G[20]) {G[12]=2;break;}
        if (G[7] || !G[14] || G[6]!=1) {G[12]=7;break;}
        if (REG(0x40000000u+PLUG)!=p || REG(0x40000000u+UNPLUG)!=u) {G[12]=9;break;}
        if (DELAY(10)) {G[12]=3;break;}
        ++G[18];
    } while (TICK-G[42]<15000u && G[18]<2000u);
    sample_owner(2); snapshot(50);
    G[19]=TICK;
    if (!G[12] && (G[7] || !G[14] || G[6]!=1)) G[12]=7;
    if (!G[12] && (G[50]-G[42]<15000u || G[41]!=19 || G[49]!=19 || G[57]!=19)) G[12]=10;
}
#undef G
