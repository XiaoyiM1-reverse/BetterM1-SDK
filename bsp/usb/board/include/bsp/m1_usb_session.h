#ifndef M1_USB_SESSION_H
#define M1_USB_SESSION_H
#include <stdint.h>
/* Polling policy, not a hardware ownership grant. */
enum m1_usb_session_stage {
    M1_USB_WAIT_PLUG=1, M1_USB_PLUG, M1_USB_PREPARE, M1_USB_INIT,
    M1_USB_POLL, M1_USB_STOP, M1_USB_RELEASE, M1_USB_RELEASED, M1_USB_RETAIN
};
enum m1_usb_session_retention {
    M1_USB_NO_FAULT=0, M1_USB_LOST_ACCESS, M1_USB_STOP_FAILED, M1_USB_RELEASE_FAILED
};
enum m1_usb_session_action {
    M1_USB_SERVICE, M1_USB_END, M1_USB_EXHAUSTED, M1_USB_ISOLATE
};
static inline enum m1_usb_session_action m1_usb_session_next(
    int accessible, int attached, uint32_t ticks_elapsed, uint32_t ms_elapsed,
    uint32_t tick_limit, uint32_t ms_limit, uint32_t remaining)
{
    if (!accessible) return M1_USB_ISOLATE;
    if (!remaining || !tick_limit || !ms_limit) return M1_USB_EXHAUSTED;
    if (!attached || ticks_elapsed >= tick_limit || ms_elapsed >= ms_limit) return M1_USB_END;
    return M1_USB_SERVICE;
}
#endif
