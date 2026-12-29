#ifndef BETTERM1_USB_LOG_H
#define BETTERM1_USB_LOG_H

#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Offer one contiguous Log span to CDC, without polling or waiting.
 * Returns bytes accepted by the stack, not bytes received by the host.
 * Serialize with Log and CDC calls in the main loop. */
size_t betterm1_usb_log_drain(size_t budget);

#ifdef __cplusplus
}
#endif
#endif
