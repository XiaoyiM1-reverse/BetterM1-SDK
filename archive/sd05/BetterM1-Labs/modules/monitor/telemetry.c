#include "telemetry.h"
#include "monitor.h"
#include "m1_cdc.h"
#include "betterm1/log.h"
#include "yl_log_frame.h"
#include <string.h>

extern uint32_t tusb_time_millis_api(void);
static yl_mon_t state;
static yl_log_frame_state_t log_state;
static uint8_t pending[YL_FRAME_MAX];
static size_t sent, length;
static bool started, link;

void telemetry_reset(void)
{
    sent = length = 0;
    link = false;
    yl_mon_step(&state, 0, false, NULL, 0, NULL, 0);
    betterm1_log_init(NULL, NULL);
}

void telemetry_step(uint32_t *rx, uint32_t *tx)
{
    const uint32_t now = tusb_time_millis_api();
    if (!started) { yl_mon_init(&state, now); started = true; }
    if (!m1_cdc_connected()) {
        if (link) telemetry_reset();
        return;
    }
    if (!link) {
        static const char msg[] = "MON-01 ready\n";
        betterm1_log_write(msg, sizeof msg - 1);
        link = true;
    }
    if (sent == length) {
        sent = 0;
        uint8_t buf[32];
        size_t room = YL_FRAME_MAX - state.parser.used;
        *rx = m1_cdc_read(buf, room < sizeof buf ? room : sizeof buf);
        length = yl_mon_step(&state, now, true, buf, *rx, pending, sizeof pending);
        if (!length && !*rx) length = yl_monitor_log_frame_build(&log_state, pending, sizeof pending, 128);
    }
    if (sent < length) {
        *tx = m1_cdc_write(pending + sent, length - sent);
        sent += *tx;
    }
    m1_cdc_flush();
}
