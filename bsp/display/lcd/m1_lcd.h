#ifndef BSP_M1_LCD_H
#define BSP_M1_LCD_H

#include <stdint.h>

/* f2 0x21d658 / 0x21a510: counts include blanking, not active pixels. */
typedef struct {
    uint16_t clocks_per_line;
    uint16_t lines_per_frame;
} m1_lcd_totals_t;

static inline m1_lcd_totals_t m1_lcd_decode_totals(uint32_t timing)
{
    m1_lcd_totals_t out = {
        (uint16_t)((timing & 0x1fffu) + 1u),
        (uint16_t)(((timing >> 16) & 0x1fffu) + 1u)
    };
    return out;
}

/* Reject floating/reset samples and totals smaller than the expected window.
 * Passing this test proves neither scanning nor ownership. */
static inline int m1_lcd_totals_fit(uint32_t timing, uint16_t width, uint16_t height)
{
    m1_lcd_totals_t t = m1_lcd_decode_totals(timing);
    return timing != 0u && timing != UINT32_MAX && width && height &&
           width <= t.clocks_per_line && height <= t.lines_per_frame;
}

/* f2 0x83f6e0: returns a bit set per matching selector, 0 for unknown.
 * 0xffff aliases selectors 0 and 16. This is not a brightness percentage. */
static inline uint32_t m1_lcd_selector_mask(uint32_t control)
{
    static const uint16_t table[17] = {
        0xffff, 0x0001, 0x0101, 0x0821, 0x1111, 0x2449, 0x2525, 0x4a95,
        0x5555, 0x55ab, 0x6b6b, 0x6db7, 0x7777, 0x7bef, 0xefef, 0xfeff, 0xffff
    };
    uint32_t mask = 0;
    for (unsigned i = 0; i < 17; ++i) {
        if (table[i] == (control >> 16)) mask |= 1u << i;
    }
    return mask;
}
#endif
