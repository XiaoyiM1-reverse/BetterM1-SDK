#include "bsp/m1_sd.h"
#include <stdlib.h>

/* No MMIO translation unit. Any preflight, even a failed one, fails the test. */
enum m1_sd_gate m1_sd_prepare(struct sd_io *io, unsigned claims,
    uint32_t hz, uint32_t budget, struct m1_sd_diag *diag)
{
    (void)io; (void)claims; (void)hz; (void)budget; (void)diag;
    abort();
}

int sd_open_hc_traced(struct sd_card *card, const struct sd_io *io, uint32_t sectors,
                      uint32_t budget, struct sd_trace_log *trace)
{
    (void)card; (void)io; (void)sectors; (void)budget; (void)trace;
    abort();
}

int sd_read_sector_traced(struct sd_card *card, uint32_t lba, uint8_t *dst,
                          uint32_t budget, struct sd_trace_log *trace)
{
    (void)card; (void)lba; (void)dst; (void)budget; (void)trace;
    abort();
}
