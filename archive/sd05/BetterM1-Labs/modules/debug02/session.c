/* P1-A session + online02 foreground pump, with rolling deadlines. */
#include "demo.h"
#include "bsp/m1_usb_session.h"
#include "m1_cdc.h"
#include "../cdc_physical/board/board.h"
#include "stream.h"
#include "yl_frame.h"
#include "yl_online.h"

extern int active_owner_ok(void);
extern bool sdk_bind(void);
extern void branch_event(unsigned);
extern volatile uint32_t gate_report[];

#define G gate_report
#define TICK (*(volatile const uint32_t *)0x415ca5b4u)
#define IDLE_MS 10000u
#define STALLED_POLLS 1920000u

static uint8_t reply[YL_FRAME_MAX];
static size_t pos, end;
static uint32_t progress, tx_since;
static bool pending;

static void reset_io(void)
{
    pos = end = 0;
    pending = false;
    yl_stream_reset();
}

static void cdc_event(uint8_t id)
{
    switch (id) {
    case 0x70: ++G[53]; reset_io(); break;
    case 0x71: if (++G[54] != 1) return; break;
    case 0x74: reset_io(); return;
    case 0xd4: case 0xd6: reset_io(); break;
    }
    branch_event(id);
}

/* A status poll or failed request must not extend a partial upload. */
bool debug_service(uint32_t now)
{
    bool connected = m1_cdc_connected();
    if (!demo_poll(now, connected)) return false;
    if (pending && now - progress >= IDLE_MS) {
        yl_disconnect();
        pending = false;
    }
    if (pos < end && now - tx_since >= IDLE_MS) return false;
    if (!connected) return true;
    if (!G[56]) { G[56] = 1; branch_event(0x80); }
    for (unsigned i = 0; i < YL_FRAME_MAX && pos == end; ++i) {
        uint8_t b;
        if (!m1_cdc_read(&b, 1)) break;
        if (!G[57]++) branch_event(0x81);
        pos = 0;
        end = yl_stream_byte(b, reply);
        if (!end) continue;
        tx_since = now;
        if (reply[8] != YL_OK) continue;
        switch (reply[3] & ~YL_RESPONSE) {
        case 0x21: case 0x22: pending = true; progress = now; break;
        case 0x20: case 0x23: case 0x25: pending = false; break;
        }
    }
    if (pos < end) {
        uint32_t n = m1_cdc_write(reply + pos, end - pos);
        if (n && !G[58]) branch_event(0x82);
        G[58] += n;
        pos += n;
    }
    m1_cdc_flush();
    return true;
}

int active_echo(void)
{
    int rc = -2;
    G[50] = M1_USB_INIT;
    if (!active_owner_ok() || !board_clock_ok()) goto lost;
    if (G[7] || G[6] != 1 || !G[14]) return -8;
    if (!sdk_bind()) return -2;
    reset_io();
    if (m1_cdc_begin(cdc_event)) {
        branch_event(0x60);
        unsigned failed_yields = 0;
        uint32_t last = tusb_time_millis_api(), stalled = 0;
        G[22] = TICK;
        /* Boot-relative discriminator, not authentication or persistent storage. */
        uint32_t session = G[22] ^ (G[80] * 2654435761u);
        demo_init(session ? session : 1, last);
        G[50] = M1_USB_POLL;
        rc = 0;
        for (;;) {
            if (!active_owner_ok() || !board_clock_ok()) goto lost;
            if (G[6] != 1 || G[7] || !G[14]) break;
            ++G[52];
            if (!m1_cdc_poll()) { rc = -3; break; }
            uint32_t now = tusb_time_millis_api();
            if (now != last) { last = now; stalled = 0; }
            else if (++stalled >= STALLED_POLLS) { rc = -6; break; }
            if (!G[55] && m1_cdc_mounted()) { G[55] = 1; branch_event(0x73); }
            if (!debug_service(now)) break;
            if (!(G[52] & 7u)) {
                if (((int (*)(uint32_t))0x1967ecu)(1)) {
                    branch_event(0x61);
                    if (++failed_yields >= 3) { rc = -5; break; }
                    continue;
                }
                failed_yields = 0;
                ++G[18];
            }
        }
    }
    reset_io();
    G[50] = M1_USB_STOP;
    branch_event(0x90);
    if (!active_owner_ok() || !board_clock_ok()) goto lost;
    if (!m1_cdc_stop()) { G[62] = M1_USB_STOP_FAILED; return -7; }
    return rc;
lost:
    G[62] = M1_USB_LOST_ACCESS;
    return -9;
}
