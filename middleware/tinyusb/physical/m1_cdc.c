#include "m1_cdc.h"
#include "tusb.h"
#include "device/dcd.h"

#include "bsp/m1_fotg_dcd.h"

static void (*observer)(uint8_t);
static bool claimed, running;

void tud_event_hook_cb(uint8_t rhport, uint32_t eventid, bool in_isr)
{
    /* The polling DCD posts from foreground context only. */
    if (rhport || in_isr || !observer) return;
    switch (eventid) {
    case DCD_EVENT_BUS_RESET: observer(M1_CDC_RESET); break;
    case DCD_EVENT_SETUP_RECEIVED: observer(M1_CDC_SETUP); break;
    case DCD_EVENT_UNPLUGGED: observer(M1_CDC_DOWN); break;
    default: break;
    }
}

void tud_umount_cb(void)
{
    if (observer) observer(M1_CDC_DOWN);
}

void tud_cdc_line_state_cb(uint8_t itf, bool dtr, bool rts)
{
    if (itf != 0) return;
    if (observer) observer((uint8_t)(M1_CDC_EVENT_LINES | (dtr ? M1_CDC_DTR : 0) |
                                   (rts ? M1_CDC_RTS : 0)));
    if (!dtr) {
        /* Drop only queued software bytes; this does not cancel live DMA. */
        tud_cdc_read_flush();
        (void)tud_cdc_write_clear();
    }
}

bool m1_cdc_begin(void (*event)(uint8_t))
{
    const tusb_rhport_init_t init = { TUSB_ROLE_DEVICE, TUSB_SPEED_HIGH };
    if (claimed || tud_inited()) return false;
    claimed = true;
    observer = event;
    running = tusb_init(0, &init);
    return running;
}

bool m1_cdc_poll(void)
{
    if (!running || !dcd_m1_poll()) {
        running = false;
        return false;
    }
    tud_task_ext(0, false);
    return true;
}

bool m1_cdc_stop(void)
{
    running = false;
    if (!claimed) return true;
    if (!dcd_m1_quiesce()) return false;
    if (tud_inited() && !tusb_deinit(0)) return false;
    observer = NULL;
    claimed = false;
    return true;
}

bool m1_cdc_mounted(void) { return running && tud_mounted(); }
bool m1_cdc_connected(void) { return running && tud_ready() && tud_cdc_connected(); }

uint32_t m1_cdc_read(void *data, uint32_t capacity)
{
    if (!data || !capacity || !m1_cdc_connected()) return 0;
    if (capacity > CFG_TUD_CDC_RX_BUFSIZE) capacity = CFG_TUD_CDC_RX_BUFSIZE;
    return tud_cdc_read(data, capacity);
}

uint32_t m1_cdc_write(const void *data, uint32_t length)
{
    if (!data || !length || !m1_cdc_connected()) return 0;
    if (length > CFG_TUD_CDC_TX_BUFSIZE) length = CFG_TUD_CDC_TX_BUFSIZE;
    uint32_t accepted = tud_cdc_write(data, length);
    (void)tud_cdc_write_flush();
    return accepted;
}

void m1_cdc_flush(void)
{
    if (m1_cdc_connected()) (void)tud_cdc_write_flush();
}
