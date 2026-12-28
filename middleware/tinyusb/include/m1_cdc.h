#ifndef BETTERM1_M1_CDC_H
#define BETTERM1_M1_CDC_H

#include "bsp/m1_usb.h"

#ifdef __cplusplus
extern "C" {
#endif

/* One serialized model instance. Keep io->ctx alive through successful stop.
 * A failed poll latches a transport fault: stop before restarting. */
bool m1_cdc_start(const m1_usb_io_t *io, uint32_t timeout_ms);
bool m1_cdc_poll(void);
bool m1_cdc_stop(void);
bool m1_cdc_connected(void); /* configured, awake and DTR asserted */
uint32_t m1_cdc_read(void *data, uint32_t capacity);
uint32_t m1_cdc_write(const void *data, uint32_t length);

#ifdef __cplusplus
}
#endif
#endif
