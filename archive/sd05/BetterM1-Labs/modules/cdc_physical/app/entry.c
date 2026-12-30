#include "module_abi.h"
#include "tusb.h"
#include "device/dcd.h"
#include "../board/board.h"
#include "../dcd/dcd_m1.h"

#ifndef CDC_PHYSICAL_RUN_MS
#define CDC_PHYSICAL_RUN_MS 120000u
#endif

static uint8_t pending[512];
static uint32_t next, end;
#ifdef HOSTED_ACTIVE
#include "bsp/m1_usb_session.h"
extern volatile uint32_t gate_report[];
extern int active_owner_ok(void);
extern void branch_event(unsigned);
#define G gate_report
#define TICK (*(volatile uint32_t *)0x415ca5b4u)
#endif

static void reset_pending(void)
{
    next = end = 0;
}

void tud_event_hook_cb(uint8_t rhport, uint32_t eventid, bool in_isr)
{
    (void)rhport;
    (void)in_isr; /* The physical DCD emits events only from the poll context. */
#ifdef HOSTED_ACTIVE
    if (eventid == DCD_EVENT_BUS_RESET) { ++G[53]; branch_event(0x70); }
    if (eventid == DCD_EVENT_SETUP_RECEIVED && ++G[54]==1) branch_event(0x71);
#endif
    if (eventid == DCD_EVENT_BUS_RESET || eventid == DCD_EVENT_UNPLUGGED)
        reset_pending();
}

void tud_umount_cb(void)
{
    reset_pending();
}

void tud_cdc_line_state_cb(uint8_t itf, bool dtr, bool rts)
{
#ifdef HOSTED_ACTIVE
    if (!itf) branch_event(0xd4u | (dtr ? 1u:0u) | (rts ? 2u:0u));
#endif
    (void)rts;
    if (itf == 0 && !dtr) {
        reset_pending();
        tud_cdc_read_flush();
        (void)tud_cdc_write_clear();
    }
}

static void echo_step(void)
{
    if (!tud_cdc_connected()) return;

    if (next == end) {
        next = 0;
        end = tud_cdc_read(pending, sizeof pending);
#ifdef HOSTED_ACTIVE
        if (end && !G[57]) branch_event(0x81);
        G[57]+=end;
#endif
    }
    if (next != end) {
        uint32_t n=tud_cdc_write(pending + next, end - next);
        next+=n;
#ifdef HOSTED_ACTIVE
        if (n && !G[58]) branch_event(0x82);
        G[58]+=n;
#endif
    }
    /* Retry even on an idle step: a previous flush may have found IN busy. */
    (void)tud_cdc_write_flush();
}

/* AAPCS: the loader supplies r0 and an 8-byte-aligned stack; the ELF loader
 * initializes .data/.bss. No logging API is needed by this module. */
__attribute__((section(".text.module_entry")))
int32_t module_entry(const struct yl_api *api)
{
#ifdef CDC_GATE
    extern int32_t gate_run(const struct yl_api *, uintptr_t);
    uintptr_t sp;
    __asm__ volatile("mov %0,sp":"=r"(sp));
    if (sp<0x415f2000u || sp>0x415f4000u || (sp&7u)) return -1;
#ifdef HOSTED_ACTIVE
    return gate_run(api,sp);
#else
    if (gate_run(api,sp)!=0) return -1;
#endif
#else
    (void)api;
    if (!board_prepare()) return -1;
#endif

#ifdef HOSTED_ACTIVE
}
int active_echo(void) {
    int rc=-2;
    G[50]=M1_USB_INIT;
    if (!active_owner_ok() || !board_clock_ok()) goto lost;
    if (G[7] || G[6]!=1 || !G[14]) return -8;
    const tusb_rhport_init_t usb={TUSB_ROLE_DEVICE,TUSB_SPEED_HIGH};
    reset_pending();
    if (tusb_init(0,&usb)) {
        branch_event(0x60);
        unsigned delay_failures=0;
        uint32_t start=tusb_time_millis_api();
        G[22]=TICK; G[50]=M1_USB_POLL;
        rc=0;
        for (;;) {
            uint32_t elapsed=tusb_time_millis_api()-start;
            enum m1_usb_session_action a=m1_usb_session_next(
                active_owner_ok() && board_clock_ok(), G[6]==1 && !G[7] && G[14],
                TICK-G[22],elapsed,120000u,CDC_PHYSICAL_RUN_MS,1920000u-G[52]);
            if (a==M1_USB_ISOLATE) goto lost;
            if (a!=M1_USB_SERVICE) { if (a==M1_USB_EXHAUSTED) rc=-6; break; }
            ++G[52];
            if (!dcd_m1_poll()) { rc=-3; break; }
            tud_task_ext(0,false);
            if (!G[55] && tud_mounted()) { G[55]=1; branch_event(0x73); }
            if (!G[56] && tud_cdc_connected()) { G[56]=1; branch_event(0x80); }
            echo_step();
            if (!(G[52]&7u)) {
                if (((int (*)(uint32_t))0x1967ecu)(1)) {
                    branch_event(0x61);
                    if (++delay_failures>=3) { rc=-5; break; }
                    continue;
                }
                delay_failures=0;
                ++G[18];
            }
        }
    }
    G[50]=M1_USB_STOP;
    branch_event(0x90);
    if (!active_owner_ok() || !board_clock_ok()) goto lost;
    if (!dcd_m1_quiesce()) { G[62]=M1_USB_STOP_FAILED; return -7; }
    if (tud_inited() && !tusb_deinit(0) && !rc) rc=-4;
    return rc;
lost:
    G[62]=M1_USB_LOST_ACCESS;
    return -9;
#else
    const tusb_rhport_init_t usb = {TUSB_ROLE_DEVICE, TUSB_SPEED_HIGH};
    int32_t rc = -2;
    reset_pending();

    if (tusb_init(0, &usb)) {
        const uint32_t start = tusb_time_millis_api();
        rc = 0;
        uint32_t budget = 50000000u;
        while (budget && (uint32_t)(tusb_time_millis_api() - start) < CDC_PHYSICAL_RUN_MS) {
            --budget;
            if (!board_clock_ok() || !dcd_m1_poll()) {
                rc = -3;
                break;
            }
            tud_task_ext(0, false);
            echo_step();
#ifdef HOSTED_BUS_MODEL
            /* Yield from the task, never from a DCD or Worker callback. */
            if (!(budget & 7u) && ((int (*)(uint32_t))0x1967ecu)(1)) {
                rc = -5;
                break;
            }
#endif
        }
        if (!budget && !rc) rc = -6;
    }

    /* Retain all ELF memory if the controller cannot be safely stopped. */
    if (!dcd_m1_quiesce()) {
#ifdef HOSTED_BUS_MODEL
        return -7; /* simulator owns the whole instance and discards it */
#else
        for (;;) { }
#endif
    }
    if (tud_inited() && !tusb_deinit(0) && rc == 0) rc = -4;
    board_finish();
    return rc;
#endif
}
