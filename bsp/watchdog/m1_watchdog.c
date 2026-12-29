#include "bsp/m1_watchdog.h"

m1_wdt_snapshot_t m1_wdt_get_status(void)
{
    /* No verified physical source. Never substitute a simulated expiry. */
    const m1_wdt_snapshot_t snapshot = {0u, 0u, 0u, 0u, 0u, M1_RESET_UNKNOWN};
    return snapshot;
}
