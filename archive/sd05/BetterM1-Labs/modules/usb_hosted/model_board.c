/* Model-only: unmapped simulator services, not physical firmware addresses. */
#include "../cdc_physical/board/board.h"
#define SERVICE(addr) ((uint32_t (*)(void))(addr))()
bool board_prepare(void) { return SERVICE(0x7ff01000u)==0x484f5354u; }
uint32_t tusb_time_millis_api(void) { return SERVICE(0x7ff01004u); }
bool board_clock_ok(void) { return true; }
void board_finish(void) { (void)SERVICE(0x7ff01008u); }
