#ifndef BETTERM1_CDC_PHYSICAL_BOARD_H
#define BETTERM1_CDC_PHYSICAL_BOARD_H

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* The f2 one-shot profile does not return after taking over the clocks. */
bool board_clock_ok(void);
bool board_prepare(void);
uint32_t tusb_time_millis_api(void);
void board_finish(void);

#ifdef __cplusplus
}

#endif

#endif
