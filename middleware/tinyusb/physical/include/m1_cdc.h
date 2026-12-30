#ifndef BETTERM1_PHYSICAL_CDC_H
#define BETTERM1_PHYSICAL_CDC_H

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

enum {
    M1_CDC_RESET = 0x70, M1_CDC_SETUP = 0x71, M1_CDC_DOWN = 0x74,
    M1_CDC_EVENT_LINES = 0xd4, M1_CDC_DTR = 1, M1_CDC_RTS = 2
};

/* Single owner. The platform binds the DCD before begin. The optional
 * observer runs synchronously, must not block or reenter the stack. */
bool m1_cdc_begin(void (*event)(uint8_t));
bool m1_cdc_poll(void);
bool m1_cdc_stop(void); /* false: keep controller, clock and RAM reserved */
bool m1_cdc_mounted(void);
bool m1_cdc_connected(void);
uint32_t m1_cdc_read(void *data, uint32_t capacity);
uint32_t m1_cdc_write(const void *data, uint32_t length);
void m1_cdc_flush(void);

#ifdef __cplusplus
}
#endif
#endif
