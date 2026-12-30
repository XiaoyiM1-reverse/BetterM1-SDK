#include "module_abi.h"
static volatile uint32_t initialized = 42, cleared;
int32_t module_main(const struct yl_api *api)
{
    uintptr_t sp;
    __asm__ volatile("mov %0, sp" : "=r"(sp));
    if (api->version != YL_ABI || api->size < sizeof(*api) ||
        sp < 0x015e6020 || sp > 0x015e6fe0 || (sp & 7u)) return -1;
    if (cleared++ || initialized++ != 42) return -2;
    api->write("hello", 5);
    return api->now() == 7 ? 42 : -12;
}
