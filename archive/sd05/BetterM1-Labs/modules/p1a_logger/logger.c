#define LOG_TAG "LOGGER"
#include "logger.h"
#include "m1_cdc.h"
#include "yl_frame.h"
#include "betterm1/log.h"
#include "betterm1/log_easylogger.h"
#include <string.h>

enum { COUNT = 1000 };
static yl_parser_t parser;
static uint8_t wire[YL_FRAME_MAX];
static size_t sent, length;
static unsigned session, sequence;
static bool ready;

bool logger_init(void)
{
    if (elog_init() != ELOG_NO_ERR) return false;
    elog_set_fmt(ELOG_LVL_INFO, ELOG_FMT_LVL | ELOG_FMT_TAG);
    elog_set_output_enabled(true);
    return true;
}

void logger_reset(void)
{
    ready = false;
    parser.used = sequence = sent = length = 0;
    betterm1_log_init(NULL, NULL);
}

static size_t reply(void)
{
    static const uint8_t name[] = "LOGGER";
    yl_frame_t f;
    while (yl_frame_drain(&parser, &f)) {
        if (f.type == YL_HELLO && !f.len) {
            if (!ready) {
                ++session;
                ready = true;
            }
            return yl_frame_encode(wire, sizeof wire, YL_RESPONSE | YL_HELLO,
                                   f.seq, name, sizeof name - 1);
        }
        if (ready && f.type == YL_PING)
            return yl_frame_encode(wire, sizeof wire, YL_RESPONSE | YL_PING,
                                   f.seq, f.payload, f.len);
    }
    return 0;
}

static size_t append(const char *data, size_t n, void *ctx)
{
    size_t *used = ctx;
    memcpy(wire + 8 + *used, data, n);
    *used += n;
    return n;
}

/* One record per free frame. A ring wrap needs at most two slices. */
static size_t record(void)
{
    _Static_assert(ELOG_LINE_BUF_SIZE <= YL_PAYLOAD_MAX, "record exceeds wire");
    _Static_assert(BETTERM1_LOG_CAPACITY > ELOG_LINE_BUF_SIZE, "ring too small");
    if (!ready || sequence > COUNT) return 0;
    if (++sequence <= COUNT) log_i("session=%u seq=%u", session, sequence);
    else log_i("session=%u done=1000 dropped=%u", session, (unsigned)betterm1_log_dropped());
    size_t used = 0;
    for (unsigned i = 0; i < 2; ++i)
        if (!betterm1_log_try_drain(append, &used, YL_PAYLOAD_MAX - used)) break;
    if (!used) return 0;
    uint8_t payload[YL_PAYLOAD_MAX];
    memcpy(payload, wire + 8, used);
    return yl_frame_encode(wire, sizeof wire, YL_LOG, sequence, payload, used);
}

void logger_step(uint32_t *rx, uint32_t *tx)
{
    *rx = *tx = 0;
    if (!m1_cdc_connected()) {
        if (ready || parser.used) logger_reset();
        return;
    }
    if (sent == length) {
        sent = 0;
        *rx = m1_cdc_read(parser.bytes + parser.used, sizeof parser.bytes - parser.used);
        parser.used += *rx;
        length = reply();
        if (!length) length = record();
    }
    if (sent < length) {
        *tx = m1_cdc_write(wire + sent, length - sent);
        sent += *tx;
    }
    m1_cdc_flush();
}
