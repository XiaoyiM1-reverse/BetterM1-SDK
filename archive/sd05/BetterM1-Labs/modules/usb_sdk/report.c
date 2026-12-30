#include "bsp/m1_fotg_dcd.h"
#include "betterm1/trace.h"
extern bool board_hal(bm_fotg210_hal_t *);
extern volatile uint32_t gate_report[];
extern void branch_event(unsigned);
static bm_trace_t trace;
static bm_fotg210_hal_t hal;
static unsigned history;
static void event(void *ctx,unsigned id,uint32_t a,uint32_t b,uint32_t c) {
    (void)ctx;
    volatile uint32_t *g=gate_report, *p=g+95;
    /* Poll index is the trace clock. Never recurse into the USB time source. */
    if (id!=0x100) bm_trace_record(&trace,g[52],id,id==0x106?BM_TRACE_ERROR:0,a);
    if (id<256) {
        if (id>=0xb0 && id<=0xb3) {
            if (!history) return;
            unsigned shift=3+5*(id-0xb0);
            if (((p[0]>>shift)&31u)!=31u) p[0]+=1u<<shift;
            if (id==0xb0) return;
        }
        branch_event(id);
        return;
    }
    switch(id) {
    case 0x100: g[59]=a; g[60]=b; g[61]=c; break;
    case 0x101:
        if (!history && !g[55]) return;
        if (!history) {
            for(unsigned i=1;i<9;i++) p[i]=0;
            p[0]=0xd8000000u;
        }
        for(unsigned i=8;i>2;--i) p[i]=p[i-2];
        p[1]=a; p[2]=b;
        if (history<4) ++history;
        p[0]=(p[0]&~7u)|history;
        break;
    case 0x102: g[104]=(1u<<24)|(a&255u)|((b&255u)<<8); g[105]=0; break;
    case 0x103: g[104]=(g[104]&0xff00ffffu)|((a&255u)<<16)|(1u<<25); g[105]=b|(c<<16); break;
    case 0x104: g[100]=a; g[101]=b; p[0]|=4; break;
    case 0x105: g[102]=a; g[103]=b; p[0]|=8; break;
    case 0x106: p[0]=0xd7000000u|(b<<8)|a; p[1]=c; break;
    case 0x107: p[2]=a; p[3]=b; p[4]=c; break;
    case 0x108: p[5]=a; p[6]=b; break;
    case 0x109: p[7]=a; p[8]=b; break;
    }
}
bool sdk_bind(void) {
    if (!board_hal(&hal)) return false;
    hal.event=event;
    return m1_fotg_bind(&hal);
}
