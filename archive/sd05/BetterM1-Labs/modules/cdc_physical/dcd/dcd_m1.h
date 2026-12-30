#ifndef CDC_PHYSICAL_DCD_M1_H
#define CDC_PHYSICAL_DCD_M1_H

#include <stdbool.h>
#include <stdint.h>

/* Call exclusively from the TinyUSB task context, immediately before tud_task.
 * True means the controller is operational, not that it processed a packet. */
bool dcd_m1_poll(void);

/* Disconnect and drain. A false result quarantines the ELF's memory and
 * clocks: do not deinitialize the board or return to the OEM loader. */
bool dcd_m1_quiesce(void);

/* Supplied by the physical board port. Monotonic, wrapping milliseconds. */
uint32_t tusb_time_millis_api(void);

#endif
