#ifndef BETTERM1_LOG_EASYLOGGER_H
#define BETTERM1_LOG_EASYLOGGER_H

#include <stdbool.h>
#include <elog.h>

#ifdef __cplusplus
extern "C" {
#endif

/* After elog_init: false for invalid input or a full filter table.
 * ELOG_FILTER_LVL_ALL removes a rule. Global/compiled limits still apply. */
bool betterm1_log_set_tag_level(const char *tag, uint8_t level);

#ifdef __cplusplus
}
#endif
#endif
