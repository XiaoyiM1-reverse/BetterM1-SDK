#ifndef BETTERM1_USB_MODEL_H
#define BETTERM1_USB_MODEL_H

#include "bsp/m1_usb.h"

/* Host-only, serialized. Events latch; the caller drives the ISR or poll.
 * Register layout and W1C are simulation assumptions, not silicon evidence. */
typedef enum { USB_MODEL_UNKNOWN, USB_MODEL_W1C, USB_MODEL_W0C } usb_model_clear_t;
typedef enum {
    USB_IDLE, USB_MAPPED, USB_PREPARED, USB_ADDRESSED, USB_TAGGED,
    USB_RUNNING, USB_NEEDS_INVALIDATE
} usb_model_phase_t;

typedef struct {
    uint8_t *cpu;
    uint8_t dma[64];
    usb_model_phase_t phase;
    uint32_t route, ps1, ps2, tag, result_tag, actual, remaining, pending_len;
    unsigned starts, stops, toggles;
    bool in, stop_blocked, map_blocked;
} usb_model_fifo_t;

typedef struct {
    usb_model_fifo_t fifo[5];
    uint32_t mps[16], setup[2], bus, status, now, delay_ms;
    usb_model_clear_t clear;
    unsigned faults, writes, prepares, invalidates;
    uint8_t address;
    bool connected, unplugged, suspended;
} m1_usb_model_t;

void m1_usb_model_init(m1_usb_model_t *m);
/* Only W1C may bind to this BSP. Other modes permit raw register tests. */
m1_usb_io_t m1_usb_model_io(m1_usb_model_t *m);
bool m1_usb_model_reset(m1_usb_model_t *m);
bool m1_usb_model_disconnect(m1_usb_model_t *m);
bool m1_usb_model_suspend(m1_usb_model_t *m, bool suspended);
bool m1_usb_model_setup(m1_usb_model_t *m, const uint8_t setup[8]);
/* One host token. False = NAK/STALL, malformed token or insufficient space.
 * delay_ms postpones DMA completion, not the host token, until advance(). */
bool m1_usb_model_in(m1_usb_model_t *m, uint8_t ep, void *data,
                     uint16_t capacity, uint16_t *actual);
bool m1_usb_model_out(m1_usb_model_t *m, uint8_t ep, const void *data, uint16_t len);
void m1_usb_model_advance(m1_usb_model_t *m, uint32_t ms);
/* Raw interrupt injection, including late/duplicate or malformed results.
 * Does not modify active DMA state. */
bool m1_usb_model_irq(m1_usb_model_t *m, unsigned ch, uint32_t tag,
                      uint32_t actual, bool done, bool error);
#endif
