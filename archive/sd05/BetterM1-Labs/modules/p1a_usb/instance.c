#include "instance.h"
#include "m1_cdc.h"

/* Each image owns its own static controller, TinyUSB queues and CDC buffers. */
#ifdef _WIN32
__declspec(dllexport)
#else
__attribute__((visibility("default")))
#endif
const instance_t *ROLE(void)
{
    static const instance_t api = { m1_cdc_start, m1_cdc_poll, m1_cdc_connected,
                                    m1_cdc_read, m1_cdc_write, m1_cdc_stop };
    return &api;
}
