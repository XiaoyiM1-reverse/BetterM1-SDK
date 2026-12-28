#include <elog.h>
#include "betterm1/log.h"

ElogErrCode elog_port_init(void) { return ELOG_NO_ERR; }
ElogErrCode elog_port_deinit(void) { return ELOG_NO_ERR; }
void elog_port_output(const char *log, size_t size) {
    (void)betterm1_log_write(log, size);
}

/* Both EasyLogger and the ring use the same serialized execution context. */
void elog_port_output_lock(void) {}
void elog_port_output_unlock(void) {}
const char *elog_port_get_time(void) { return ""; }
const char *elog_port_get_p_info(void) { return ""; }
const char *elog_port_get_t_info(void) { return ""; }
