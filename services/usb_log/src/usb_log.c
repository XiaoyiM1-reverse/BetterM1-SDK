#include "betterm1/usb_log.h"
#include "betterm1/log.h"
#include "m1_cdc.h"

static size_t offer(const char *data, size_t size, void *ctx)
{
    (void)ctx;
    return m1_cdc_write(data, (uint32_t)size);
}

size_t betterm1_usb_log_drain(size_t budget)
{
#if SIZE_MAX > UINT32_MAX
    if (budget > UINT32_MAX) budget = UINT32_MAX;
#endif
    return betterm1_log_try_drain(offer, NULL, budget);
}
