#include "module_abi.h"

enum { WORDS = 64 };
static volatile uint32_t seed = 0x5a, data[WORDS];

int32_t module_main(const struct yl_api *api)
{
    if (api->version != YL_ABI || api->size < sizeof(*api) || !(api->caps & YL_LOG)) return -1;
    if (seed != 0x5a) return -2;
    for (unsigned i = 0; i < WORDS; ++i) {
        if (data[i]) return -3;
        data[i] = seed ^ i;
    }
    int32_t sum = 0;
    for (unsigned i = 0; i < WORDS; ++i) {
        uint32_t value = data[i];
        if (value != (0x5au ^ i)) return -4;
        sum += (int32_t)value;
    }
    seed++;
    api->write("memok", 5);
    return sum;
}
