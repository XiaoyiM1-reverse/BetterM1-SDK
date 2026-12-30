#include "module_abi.h"

static volatile uint32_t deadline = 4, elapsed;

int32_t module_main(const struct yl_api *api)
{
    if (api->version != YL_ABI || api->size < sizeof(*api) ||
        (api->caps & (YL_TIME | YL_LOG)) != (YL_TIME | YL_LOG)) return -1;
    if (elapsed || deadline != 4) return -2;
    uint32_t now = api->now();
    if (now < deadline) return -3;
    elapsed = now - deadline;
    deadline = now;
    api->write("timer", 5);
    return (int32_t)elapsed;
}
