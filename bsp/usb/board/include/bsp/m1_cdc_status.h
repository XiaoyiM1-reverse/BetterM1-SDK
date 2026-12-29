#ifndef M1_CDC_STATUS_H
#define M1_CDC_STATUS_H
#include <stdint.h>

/* Class OUT request shape only. Caller must establish transaction ownership,
 * endpoint state, configuration, DMA retirement and the status contract. */
enum m1_cdc_status_kind { M1_CDC_STRICT, M1_CDC_LINES, M1_CDC_CODING };
static inline enum m1_cdc_status_kind m1_cdc_status_classify(
    const uint8_t *setup, uint8_t control_itf, uint16_t actual)
{
    if (!setup || setup[0]!=0x21 || setup[3] || setup[4]!=control_itf ||
        setup[5] || setup[7] || setup[6]!=actual) return M1_CDC_STRICT;
    if (setup[1]==0x22 && setup[2]<=3 && !actual) return M1_CDC_LINES;
    if (setup[1]==0x20 && !setup[2] && actual==7) return M1_CDC_CODING;
    return M1_CDC_STRICT;
}
#endif
