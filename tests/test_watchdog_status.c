#include "bsp/m1_watchdog.h"

int main(void)
{
    const m1_wdt_snapshot_t s = m1_wdt_get_status();
    return s.capabilities != 0 || s.valid != 0 || s.cause != M1_RESET_UNKNOWN;
}
