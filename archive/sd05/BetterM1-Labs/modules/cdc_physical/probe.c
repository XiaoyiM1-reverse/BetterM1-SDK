#include "module_abi.h"
static volatile uint32_t seed=0x1256a1u, fresh;
int32_t probe(const struct yl_api *api) {
    uintptr_t sp;
    __asm__ volatile("mov %0, sp":"=r"(sp));
    if (sp < 0x415f2000u || sp > 0x415f4000u || (sp & 7u)) return -1;
    if (api->version != YL_ABI || api->size != sizeof *api || fresh++) return -2;
    return seed++ == 0x1256a1u ? 0x454c4601 : -3;
}
