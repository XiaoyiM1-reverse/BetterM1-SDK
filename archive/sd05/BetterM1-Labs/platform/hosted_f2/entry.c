/* 3.2-f2 task adapter. The guest owns the loop, not the SDK. */
#include "module_abi.h"
#include "bsp/m1_usb_session.h"
#include "m1_cdc.h"
#ifdef YL_TELEMETRY
#include "telemetry.h"
#define usb_echo_reset telemetry_reset
#define usb_echo_step telemetry_step
#else
#include "usb_echo.h"
#endif
#include "../../modules/cdc_physical/board/board.h"

#ifndef CDC_PHYSICAL_RUN_MS
#define CDC_PHYSICAL_RUN_MS 120000u
#endif

extern int32_t gate_run(const struct yl_api *, uintptr_t);
extern int active_owner_ok(void);
extern bool sdk_bind(void);
extern void branch_event(unsigned);
extern volatile uint32_t gate_report[];

#define G gate_report
#define TICK (*(volatile const uint32_t *)0x415ca5b4u)

static int host_yield(void)
{
    return ((int (*)(uint32_t))0x1967ecu)(1);
}

/* The same EABI stack and entry section are required by the existing loader. */
__attribute__((section(".text.module_entry")))
int32_t module_entry(const struct yl_api *api)
{
    uintptr_t sp;
    __asm__ volatile("mov %0,sp":"=r"(sp));
    if (sp < 0x415f2000u || sp > 0x415f4000u || (sp & 7u)) return -1;
    return gate_run(api, sp);
}

static void cdc_event(uint8_t id)
{
    switch (id) {
    case 0x70:
        ++G[53];
        usb_echo_reset();
        break;
    case 0x71:
        if (++G[54] != 1) return;
        break;
    case 0x74:
        usb_echo_reset();
        return;
    case 0xd4: case 0xd6:
        usb_echo_reset();
        break;
    default:
        break;
    }
    branch_event(id);
}

static void service_echo(void)
{
    uint32_t rx = 0, tx = 0;
    if (!G[55] && m1_cdc_mounted()) { G[55] = 1; branch_event(0x73); }
    if (!G[56] && m1_cdc_connected()) { G[56] = 1; branch_event(0x80); }
    usb_echo_step(&rx, &tx);
    if (rx && !G[57]) branch_event(0x81);
    if (tx && !G[58]) branch_event(0x82);
    G[57] += rx;
    G[58] += tx; /* accepted by the stack, not a host receipt */
}

/* Called by gate_run after the admission and board preparation checks.
 * G[62] requests quarantine in active.h: no clock release or buffer reuse. */
int active_echo(void)
{
    int rc = -2;
    G[50] = M1_USB_INIT;
    if (!active_owner_ok() || !board_clock_ok()) goto lost;
    if (G[7] || G[6] != 1 || !G[14]) return -8;
    if (!sdk_bind()) return -2;
    usb_echo_reset();
    if (m1_cdc_begin(cdc_event)) {
        branch_event(0x60);
        unsigned failed_yields = 0;
        const uint32_t start = tusb_time_millis_api();
        G[22] = TICK;
        G[50] = M1_USB_POLL;
        rc = 0;
        for (;;) {
            uint32_t elapsed = tusb_time_millis_api() - start;
            enum m1_usb_session_action a = m1_usb_session_next(
                active_owner_ok() && board_clock_ok(), G[6] == 1 && !G[7] && G[14],
                TICK - G[22], elapsed, 120000u, CDC_PHYSICAL_RUN_MS, 1920000u - G[52]);
            if (a == M1_USB_ISOLATE) goto lost;
            if (a != M1_USB_SERVICE) {
                if (a == M1_USB_EXHAUSTED) rc = -6;
                break;
            }
            ++G[52];
            if (!m1_cdc_poll()) { rc = -3; break; }
            service_echo();
            if (!(G[52] & 7u)) {
                if (host_yield()) {
                    branch_event(0x61);
                    if (++failed_yields >= 3) { rc = -5; break; }
                    continue;
                }
                failed_yields = 0;
                ++G[18];
            }
        }
    }
    G[50] = M1_USB_STOP;
    branch_event(0x90);
    if (!active_owner_ok() || !board_clock_ok()) goto lost;
    if (!m1_cdc_stop()) { G[62] = M1_USB_STOP_FAILED; return -7; }
    return rc;
lost:
    G[62] = M1_USB_LOST_ACCESS;
    return -9;
}
