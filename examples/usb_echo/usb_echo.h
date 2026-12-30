#ifndef BETTERM1_USB_ECHO_H
#define BETTERM1_USB_ECHO_H
#include <stdint.h>

/* Reset before begin, on reset, disconnect, unmount and DTR clear. */
void usb_echo_reset(void);
/* Single foreground step. Optional outputs are byte deltas, not totals. */
void usb_echo_step(uint32_t *rx, uint32_t *tx);
#endif
