#include "betterm1/log_easylogger.h"
#include "betterm1/log.h"

static bool initialized;
ElogErrCode elog_port_init(void) { initialized = true; return ELOG_NO_ERR; }
ElogErrCode elog_port_deinit(void) { initialized = false; return ELOG_NO_ERR; }

bool betterm1_log_set_tag_level(const char *tag, uint8_t level) {
    if (!initialized || !tag || !*tag || level > ELOG_LVL_VERBOSE) return false;
    for (size_t i = 0; tag[i]; ++i)
        if (i == ELOG_FILTER_TAG_MAX_LEN) return false;
    elog_set_filter_tag_lvl(tag, level);
    return elog_get_filter_tag_lvl(tag) == level;
}

void elog_port_output(const char *log, size_t size) {
    (void)betterm1_log_write(log, size);
}

/* Both EasyLogger and the ring use the same serialized execution context. */
void elog_port_output_lock(void) {}
void elog_port_output_unlock(void) {}
const char *elog_port_get_time(void) { return ""; }
const char *elog_port_get_p_info(void) { return ""; }
const char *elog_port_get_t_info(void) { return ""; }
