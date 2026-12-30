#ifndef LAB_USB_READONLY_SAMPLE_H
#define LAB_USB_READONLY_SAMPLE_H

#include "m1_usb_model.h"

_Static_assert(M1_USB_CHANNELS == 5 && M1_USB_DISGR3 == 0x328 &&
               M1_USB_PS1(0) == 0x300 && M1_USB_PS1(1) == 0x308 &&
               M1_USB_PS1(2) == 0x310 && M1_USB_PS1(3) == 0x318 &&
               M1_USB_PS1(4) == 0x320, "review USB snapshot labels");

/* Host only. Caller supplies a fully initialized, serialized RAM snapshot.
 * No register callbacks; the offset is a label, never a pointer. */
static inline bool usb_sample(const m1_usb_model_t *snapshot, uint32_t offset,
                              uint32_t *out)
{
    if (!snapshot || !out || snapshot->clear != USB_MODEL_W1C) return false;
    if (offset == M1_USB_DISGR3) {
        *out = snapshot->status;
        return true;
    }
    for (unsigned ch = 0; ch < M1_USB_CHANNELS; ++ch) {
        if (offset == M1_USB_PS1(ch)) {
            *out = snapshot->fifo[ch].ps1;
            return true;
        }
    }
    return false; /* No fallback, no masked/rounded address, out unchanged. */
}

#endif
