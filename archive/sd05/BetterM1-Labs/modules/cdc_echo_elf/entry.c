#include "echo.h"
#include <stddef.h>

/* Model caller supplies stack, zeroed BSS and a live injected I/O context.
 * action: 0=start, 1=poll, 2=stop. No camera or hosted module ABI. */
int echo_model_entry(unsigned action, const m1_usb_io_t *io)
{
    switch (action) {
    case 0:
        if (!io || !io->simulation || !m1_cdc_start(io, 1000)) return 0;
        echo_reset();
        return 1;
    case 1: return echo_poll();
    case 2: return m1_cdc_stop();
    default: return 0;
    }
}

void *memcpy(void *dst, const void *src, size_t n)
{
    volatile unsigned char *d = dst;
    const unsigned char *s = src;
    while (n--) *d++ = *s++;
    return dst;
}

void *memset(void *dst, int value, size_t n)
{
    volatile unsigned char *d = dst;
    while (n--) *d++ = (unsigned char)value;
    return dst;
}
