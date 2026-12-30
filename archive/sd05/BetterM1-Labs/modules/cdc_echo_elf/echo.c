#include "echo.h"

static uint8_t pending[128];
static uint32_t next, end;

void echo_reset(void)
{
    next = end = 0;
}

bool echo_poll(void)
{
    if (!m1_cdc_poll()) return false;
    if (!m1_cdc_connected()) {
        echo_reset();
        return true;
    }
    if (next == end) {
        next = 0;
        end = m1_cdc_read(pending, sizeof pending);
    }
    if (next != end) next += m1_cdc_write(pending + next, end - next);
    return true;
}
