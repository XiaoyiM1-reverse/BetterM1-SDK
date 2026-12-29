#include "bsp/m1_cdc_status.h"
#include "bsp/m1_fotg210.h"
int main(void) {
    if (m1_fotg_vdma_offset(0)!=0x300 || m1_fotg_vdma_offset(4)!=0x320 ||
        m1_fotg_vdma_offset(0x82)!=UINT32_MAX) return 5;
    for (unsigned i=0;i<128;i++) {
        uint32_t a=0x12000000u|i;
        if (m1_fotg_dar_config(a,1)!=(a|128u) || m1_fotg_dar_config(a|128u,0)!=a) return 6;
    }
    uint8_t s[8]={0x21,0x22};
    for (unsigned i=0;i<256;i++) {
        s[2]=(uint8_t)i;
        if (m1_cdc_status_classify(s,0,0)!=(i<4?M1_CDC_LINES:M1_CDC_STRICT)) return 1;
    }
    s[2]=0; s[1]=0x20; s[6]=7;
    if (m1_cdc_status_classify(s,0,7)!=M1_CDC_CODING) return 2;
    if (m1_cdc_status_classify(s,0,6)||m1_cdc_status_classify(s,1,7)||m1_cdc_status_classify(0,0,0)) return 3;
    for(unsigned i=0;i<8;i++) {
        s[i]^=128;
        if(m1_cdc_status_classify(s,0,7)) return 4;
        s[i]^=128;
    }
    return 0;
}
