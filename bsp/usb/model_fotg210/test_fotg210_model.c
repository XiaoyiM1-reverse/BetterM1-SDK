#include "bsp/m1_fotg210_model.h"
#undef NDEBUG
#include <assert.h>
#include <stdint.h>
int main(void){
 bm_fotg210_model_t m; bm_fotg210_model_init(&m);
 bm_fotg210_hal_t h=bm_fotg210_model_hal(&m); _Alignas(32) uint8_t b[512]; uint32_t bus=0,now=0;
 assert(h.owned(h.ctx)); assert(h.now_ms(h.ctx,&now)&&now==0);
  assert(h.dma_map(h.ctx,b,sizeof b,&bus)); assert(bus==0x10000);
  assert(h.dma_prepare(h.ctx,b,sizeof b,false));
  m.delay_ms=5;
  h.write32(h.ctx,0x30c,bus);
  h.write32(h.ctx,0x308,64u<<8|1u);
  bm_fotg210_model_advance(&m,4); assert(!m.status);
  bm_fotg210_model_advance(&m,1); assert(m.status==2 && !(h.read32(h.ctx,0x308)&1));
  h.write32(h.ctx,0x328,2); assert(h.dma_complete(h.ctx,b,sizeof b,false));
  m.start_stuck=true;
  assert(h.dma_prepare(h.ctx,b,sizeof b,true)); h.write32(h.ctx,0x314,bus);
  h.write32(h.ctx,0x310,64u<<8|3u); bm_fotg210_model_advance(&m,100);
  assert(bm_fotg210_model_irq(&m,2,0,64,true,true)); assert(m.status==0x40004);
  h.write32(h.ctx,0x328,m.status); assert(!h.dma_complete(h.ctx,b,sizeof b,true));
  assert(!m.faults);
 assert(bm_fotg210_model_disconnect(&m)); assert(!h.owned(h.ctx));
 return 0;
}
