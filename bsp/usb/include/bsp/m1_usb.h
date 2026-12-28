#ifndef BETTERM1_BSP_M1_USB_H
#define BETTERM1_BSP_M1_USB_H

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Serialized, single-owner simulation. No physical MMIO backend. Full speed,
 * EP0 + four independently assigned FIFOs. Channel 0 = control, k+1 = FIFO k.
 * Caller serializes all entry points. Event sink must only enqueue/copy;
 * events are borrowed until callback return. No heap or blocking waits. */
enum { M1_USB_CHANNELS = 5, M1_USB_MPS = 64, M1_USB_EP_MAX = 8 };
typedef enum { M1_USB_CONTROL = 0, M1_USB_BULK = 2, M1_USB_INTERRUPT = 3 } m1_usb_type_t;
typedef enum {
    M1_USB_RESET, M1_USB_SETUP, M1_USB_XFER, M1_USB_UNPLUG,
    M1_USB_SUSPEND, M1_USB_RESUME
} m1_usb_event_type_t;
typedef enum { M1_USB_OK, M1_USB_ERROR, M1_USB_TIMEOUT } m1_usb_result_t;
typedef struct {
    m1_usb_event_type_t type;
    m1_usb_result_t result;
    uint8_t ep;
    uint8_t setup[8];
    uint16_t actual;
} m1_usb_event_t;
typedef void (*m1_usb_notify_t)(void *user, const m1_usb_event_t *event, bool in_isr);

/* Injected model-only register contract, byte offsets, 32-bit access.
 * BUS and DISGR3 are W1C snapshots. SETUP words are little endian.
 * Each START transfers one packet; DMA writes RESULT_TAG and ACTUAL before
 * clearing START and latching DONE. ERROR may leave START set.
 * STOP is synchronous only when stop returns true;
 * otherwise retain ownership until a later stop succeeds. */
enum {
    M1_USB_BUS = 0x400, M1_USB_SETUP_LO = 0x404, M1_USB_SETUP_HI = 0x408,
    M1_USB_ADDRESS = 0x40c, M1_USB_CONNECT = 0x410,
    M1_USB_BUS_RESET = 1, M1_USB_BUS_SETUP = 2, M1_USB_BUS_UNPLUG = 4,
    M1_USB_BUS_SUSPEND = 8, M1_USB_BUS_RESUME = 16,
    M1_USB_DISGR3 = 0x328, M1_USB_START = 1, M1_USB_IN = 2,
    M1_USB_STALL = 0x100, M1_USB_RESET_TOGGLE = 0x200
};
#define M1_USB_MPS_REG(ep) (((ep) & 0x80u ? 0x160u : 0x180u) + 4u * (((ep) & 15u) - 1u))
#define M1_USB_PS1(ch) (0x300u + 8u * (ch)) /* len << 8 | IN | START */
#define M1_USB_PS2(ch) (0x304u + 8u * (ch)) /* bus address */
#define M1_USB_ROUTE(ch) (0x420u + 16u * (ch)) /* ep | type << 16 | STALL | RESET_TOGGLE; 0 disables noncontrol */
#define M1_USB_TAG(ch) (0x424u + 16u * (ch))
#define M1_USB_RESULT_TAG(ch) (0x428u + 16u * (ch))
#define M1_USB_ACTUAL(ch) (0x42cu + 16u * (ch))
#define M1_USB_DONE(ch) (1u << (ch))
#define M1_USB_ERR(ch) (1u << (8u + (ch)))

typedef struct {
    void *ctx;
    bool simulation; /* must be true */
    bool exclusive;  /* clocks, PHY, IRQ, RAM, DMA and host handoff granted */
    uint32_t (*read)(void *ctx, uint32_t offset);
    void (*write)(void *ctx, uint32_t offset, uint32_t value);
    uint32_t (*millis)(void *ctx);
    /* Map a whole isolated bounce slot (64 B); return a 32-byte aligned bus
     * address. Mapping remains valid until completion or confirmed stop. */
    bool (*map)(void *ctx, uint8_t ch, uint8_t *slot, uint32_t *bus);
    void (*prepare)(void *ctx, uint8_t *slot, bool in); /* clean/drain; OUT also invalidate */
    void (*invalidate)(void *ctx, uint8_t *slot); /* OUT after DMA */
    bool (*stop)(void *ctx, uint8_t ch);
} m1_usb_io_t;

typedef struct {
    uint8_t *buffer;
    uint32_t tag, started;
    uint16_t total, actual;
    uint8_t ep, type, mps, packet;
    bool stalled, busy, stopping, deferred;
    m1_usb_result_t stop_result; /* OK denotes silent cancellation */
} m1_usb_channel_t;

typedef struct {
    m1_usb_io_t io;
    m1_usb_notify_t notify;
    void *user;
    uint32_t timeout_ms, sequence, suspended_at;
    m1_usb_channel_t channels[M1_USB_CHANNELS];
    uint8_t slots[M1_USB_CHANNELS * M1_USB_MPS + 31];
    uint8_t pending_address;
    bool address_pending, initialized, connected, irq_enabled, suspended;
} m1_usb_t;

/* Zero initialize before first use. A failed stop quarantines the channel;
 * retry cancel/deinit before reusing storage. Timeout applies per packet,
 * excluding suspended time. Service poll at least once per timeout interval.
 * User buffers must remain valid until completion or confirmed cancellation.
 * A bus reset or unplug event confirms teardown of every active channel. */
bool m1_usb_init(m1_usb_t *dev, const m1_usb_io_t *io, uint32_t timeout_ms,
                 m1_usb_notify_t notify, void *user);
bool m1_usb_deinit(m1_usb_t *dev);
bool m1_usb_connect(m1_usb_t *dev, bool on);
void m1_usb_irq_enable(m1_usb_t *dev, bool on);
void m1_usb_irq(m1_usb_t *dev);  /* enabled IRQ, in_isr=true */
void m1_usb_poll(m1_usb_t *dev); /* process events even if masked, then timeouts */
bool m1_usb_open(m1_usb_t *dev, uint8_t ep, m1_usb_type_t type, uint16_t mps);
bool m1_usb_close(m1_usb_t *dev, uint8_t ep);
bool m1_usb_close_all(m1_usb_t *dev); /* noncontrol only */
bool m1_usb_stall(m1_usb_t *dev, uint8_t ep, bool stalled);
bool m1_usb_cancel(m1_usb_t *dev, uint8_t ep); /* silent, no success event */
bool m1_usb_xfer(m1_usb_t *dev, uint8_t ep, uint8_t *buffer, uint16_t length);
bool m1_usb_set_address(m1_usb_t *dev, uint8_t address); /* queues EP0 IN ZLP */

#ifdef __cplusplus
}
#endif
#endif
