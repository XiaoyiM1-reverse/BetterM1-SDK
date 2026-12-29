#ifndef BETTERM1_BSP_M1_USB_BOARD_H
#define BETTERM1_BSP_M1_USB_BOARD_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Software checklist, NOT controller bits. Set only for reviewed board evidence. */
enum {
    M1_USB_BOARD_WINDOW       = 1u << 0,
    M1_USB_BOARD_STATUS_ACK   = 1u << 1,
    M1_USB_BOARD_IRQ_ROUTE    = 1u << 2,
    M1_USB_BOARD_CLOCK_RESET  = 1u << 3,
    M1_USB_BOARD_PHY_VBUS     = 1u << 4,
    M1_USB_BOARD_EP_FIFO      = 1u << 5,
    M1_USB_BOARD_DMA_MAP      = 1u << 6,
    M1_USB_BOARD_CACHE        = 1u << 7,
    M1_USB_BOARD_DMA_STOP     = 1u << 8,
    M1_USB_BOARD_TIMEBASE     = 1u << 9,
    M1_USB_BOARD_REQUIRED     = (1u << 10) - 1u
};

/* Live ownership is independent of documented capabilities. */
typedef enum {
    M1_USB_OWNER_UNKNOWN, M1_USB_OWNER_HOST, M1_USB_OWNER_EXCLUSIVE
} m1_usb_board_owner_t;

typedef struct {
    uint32_t verified;
    m1_usb_board_owner_t owner;
} m1_usb_board_evidence_t;

/* Every returned bit is a blocker. NO_BACKEND is unconditional in this SDK. */
enum {
    M1_USB_BOARD_INVALID     = 1u << 0,
    M1_USB_BOARD_NOT_OWNED   = 1u << 1,
    M1_USB_BOARD_INCOMPLETE  = 1u << 2,
    M1_USB_BOARD_NO_BACKEND  = 1u << 3
};
typedef struct {
    uint32_t missing;  /* M1_USB_BOARD_REQUIRED subset */
    uint32_t blockers;
} m1_usb_board_report_t;

/* Pure preflight. NULL means no evidence. Never acquires resources or binds IO. */
m1_usb_board_report_t m1_usb_board_prepare(const m1_usb_board_evidence_t *evidence);

#ifdef __cplusplus
}
#endif
#endif
