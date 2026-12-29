#ifndef BETTERM1_M1_WATCHDOG_H
#define BETTERM1_M1_WATCHDOG_H
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif

/* Capability bits describe verified SDK operations, not silicon presence. */
enum {
    M1_WDT_STATUS = 1u, M1_WDT_TIMEOUT = 2u, M1_WDT_REMAINING = 4u,
    M1_WDT_SERVICE = 8u, M1_WDT_RESET_CAUSE = 16u
};
typedef enum {
    M1_RESET_UNKNOWN, M1_RESET_POWER_ON, M1_RESET_WATCHDOG,
    M1_RESET_SOFTWARE, M1_RESET_EXTERNAL, M1_RESET_BROWNOUT
} m1_reset_cause_t;
typedef struct {
    uint32_t capabilities;
    uint32_t valid; /* Only flagged observations have meaningful values. */
    uint32_t enabled;
    uint32_t timeout_ticks;
    uint32_t remaining_ticks;
    m1_reset_cause_t cause;
} m1_wdt_snapshot_t;

/* No register access. Empty validity is distinct from a stopped watchdog. */
m1_wdt_snapshot_t m1_wdt_get_status(void);
#ifdef __cplusplus
}
#endif
#endif
