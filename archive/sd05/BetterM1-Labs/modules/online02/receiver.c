/* Data-only CDC staging experiment. Reuse the proven hosted lifecycle. */
#include "logger.h"
#include "m1_cdc.h"
#include "stream.h"
#include "yl_frame.h"

static uint8_t reply[YL_FRAME_MAX];
static size_t pos, end;

bool logger_init(void) { return true; }
void logger_reset(void) {
    pos = end = 0;
    yl_stream_reset();
}

void logger_step(uint32_t *rx, uint32_t *tx) {
    if (!m1_cdc_connected()) return;
    for (unsigned i = 0; i < YL_FRAME_MAX && pos == end; ++i) {
        uint8_t b;
        if (!m1_cdc_read(&b, 1)) break;
        ++*rx;
        pos = 0;
        end = yl_stream_byte(b, reply);
    }
    if (pos < end) {
        uint32_t n = m1_cdc_write(reply + pos, end - pos);
        pos += n;
        *tx += n;
    }
    m1_cdc_flush();
}
