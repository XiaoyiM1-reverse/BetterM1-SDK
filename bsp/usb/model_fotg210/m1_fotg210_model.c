#include "bsp/m1_fotg210_model.h"
#include <string.h>

enum { BUS=0x14c, PS=0x300, STATUS=0x328, SLOT=0x10000 };
static uint32_t rd(void *ctx,uint32_t off) {
    bm_fotg210_model_t *m=ctx;
    if (off>=sizeof m->regs || off%4) { ++m->faults; return UINT32_MAX; }
    if (off==STATUS) return m->status;
    if (off>=PS && off<STATUS) {
        bm_fotg210_channel_t *f=&m->channel[(off-PS)/8];
        return off%8 ? f->ps2 : f->ps1;
    }
    return m->regs[off/4];
}
static void wr(void *ctx,uint32_t off,uint32_t v) {
    bm_fotg210_model_t *m=ctx;
    ++m->writes;
    if (off>=sizeof m->regs || off%4) { ++m->faults; return; }
    if (off==STATUS || off==BUS) {
        uint32_t *r=off==STATUS ? &m->status : &m->regs[off/4];
        *r &= m->w1c ? ~v : v;
    } else if (off>=PS && off<STATUS) {
        bm_fotg210_channel_t *f=&m->channel[(off-PS)/8];
        if (f->active) { ++m->faults; return; }
        if (off%8) { f->ps2=v; return; }
        f->ps1=v;
        if (!(v&1)) return;
        if (!m->prepared || f->ps2!=SLOT || ((v>>8)&0x1ffff)>512 || !!(v&2)!=m->in) {
            ++m->faults; return;
        }
        for (unsigned i=0;i<5;i++) if (m->channel[i].active) { ++m->faults; return; }
        f->active=true; ++f->starts; f->remaining_ms=m->delay_ms;
    } else m->regs[off/4]=v;
}
static bool now(void *ctx,uint32_t *v) { *v=((bm_fotg210_model_t*)ctx)->now_ms; return true; }
static bool map(void *ctx,void *b,size_t n,uint32_t *out) {
    bm_fotg210_model_t *m=ctx;
    if (!b || n!=512 || ((uintptr_t)b&31u) || !out || m->prepared) return false;
    m->slot=b; *out=SLOT; return true;
}
static bool prepare(void *ctx,void *b,size_t n,bool in) {
    bm_fotg210_model_t *m=ctx;
    if (!b || n!=512 || m->slot!=b || m->prepared) return false;
    m->prepared=true; m->in=in; ++m->prepares; return true;
}
static bool complete(void *ctx,void *b,size_t n,bool in) {
    bm_fotg210_model_t *m=ctx;
    if (!m->prepared || m->slot!=b || n!=512 || in!=m->in || m->status) return false;
    for(unsigned i=0;i<5;i++) if(m->channel[i].ps1&1) return false;
    m->prepared=false; ++m->invalidates; return true;
}
static void barrier(void *ctx) { ++((bm_fotg210_model_t*)ctx)->barriers; }
static bool owned(void *ctx) { return ((bm_fotg210_model_t*)ctx)->connected; }
void bm_fotg210_model_init(bm_fotg210_model_t *m) {
    memset(m,0,sizeof *m); m->w1c=true; m->connected=true;
}
bm_fotg210_hal_t bm_fotg210_model_hal(bm_fotg210_model_t *m) {
    bm_fotg210_hal_t h={m,rd,wr,now,map,prepare,complete,barrier,owned,NULL}; return h;
}
void bm_fotg210_model_advance(bm_fotg210_model_t *m,uint32_t ms) {
    m->now_ms+=ms;
    for(unsigned i=0;i<5;i++) {
        bm_fotg210_channel_t *f=&m->channel[i];
        if (!f->active || m->start_stuck) continue;
        if(f->remaining_ms>ms) { f->remaining_ms-=ms; continue; }
        f->active=false; f->ps1&=~1u; m->status|=BM_FOTG210_DONE(i); ++m->completes;
    }
}
bool bm_fotg210_model_irq(bm_fotg210_model_t *m,unsigned n,uint32_t tag,uint32_t actual,bool done,bool error) {
    if(n>=5 || (!done&&!error)) return false;
    m->channel[n].result_tag=tag; m->channel[n].actual=actual;
    if(done) m->status|=BM_FOTG210_DONE(n);
    if(error) m->status|=BM_FOTG210_ERROR(n);
    return true;
}
bool bm_fotg210_model_reset(bm_fotg210_model_t *m) {
    if(!m->connected) return false;
    m->regs[BUS/4]|=1; return true;
}
bool bm_fotg210_model_disconnect(bm_fotg210_model_t *m) {
    if(!m->connected) return false;
    m->connected=false; return true;
}
