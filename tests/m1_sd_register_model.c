#include <stdint.h>
#include "bsp/m1_sd.h"
#include "bsp/m1_sd_config.h"
#include "bsp/m1_dma.h"
#include "bsp/sdhci.h"

struct reg_model {
    uint32_t sd[0x44 / 4];
    uint32_t dma_status;
    unsigned sd_reads;
    unsigned dma_reads;
    unsigned total_writes;
    unsigned present_reads;
    unsigned invalidate_present_after;
    unsigned dma_fail_after;
};
static struct reg_model *active_model;
uint32_t sd_test_read(void *base, uint32_t offset);
void sd_test_write(void *base, uint32_t offset, uint32_t value);

uint32_t sd_test_read(void *base, uint32_t offset)
{
    struct reg_model *m = active_model;
    if ((uintptr_t)base == M1_SD_DMA_BASE && offset == M1_DMA_STATUS) {
        ++m->dma_reads;
        if (m->dma_fail_after && m->dma_reads > m->dma_fail_after) return 0;
        return m->dma_status;
    }
    if ((uintptr_t)base != M1_SD_BASE || (offset & 3u) || offset >= sizeof m->sd)
        return UINT32_MAX;
    ++m->sd_reads;
    if (offset == SDH_PRESENT) {
        ++m->present_reads;
        if (m->invalidate_present_after &&
            m->present_reads > m->invalidate_present_after) return 0;
    }
    return m->sd[offset / 4];
}

void sd_test_write(void *base, uint32_t offset, uint32_t value)
{
    struct reg_model *m = active_model;
    (void)offset;
    (void)value;
    (void)base;
    ++m->total_writes;
}

#define CHECK(x) do { if (!(x)) return __LINE__; } while (0)

static void init_ready(struct reg_model *m)
{
    m->sd_reads = 0;
    m->dma_reads = 0;
    m->total_writes = 0;
    m->present_reads = 0;
    m->invalidate_present_after = 0;
    m->dma_fail_after = 0;
    m->sd[SDH_PRESENT / 4] = SDH_CARD_STABLE;
    m->sd[SDH_CLOCK / 4] = SDH_CLOCK_ON | (M1_SD_DIV_24 << SDH_DIV_SHIFT);
    m->sd[SDH_ENABLE / 4] = M1_SD_REQUIRED_EVENTS;
    m->dma_status = M1_DMA_AVAILABLE;
}

int main(void)
{
    struct reg_model m = {0};
    active_model = &m;
    const unsigned required = M1_SD_EXCLUSIVE | M1_SD_DMA_STOPPED |
                              M1_SD_IDENT_BUS | M1_SD_DEVICE_MAPPING;
    const unsigned claim_bits[] = { M1_SD_EXCLUSIVE, M1_SD_DMA_STOPPED,
                                    M1_SD_IDENT_BUS, M1_SD_DEVICE_MAPPING };
    struct sd_io io;
    struct m1_sd_diag d;

    for (unsigned mask = 0; mask < 16; ++mask) {
        unsigned claims = 0;
        for (unsigned bit = 0; bit < 4; ++bit)
            if (mask & (1u << bit)) claims |= claim_bits[bit];
        if (claims == required) continue;
        init_ready(&m);
        io = (struct sd_io){(void *)M1_SD_BASE, sd_test_read, sd_test_write};
        CHECK(m1_sd_bind(&io, claims) == M1_SD_UNCLAIMED);
        CHECK(!io.read && !io.write && !io.ctx && !m.sd_reads &&
              !m.dma_reads && !m.total_writes);
        init_ready(&m);
        io = (struct sd_io){(void *)M1_SD_BASE, sd_test_read, sd_test_write};
        CHECK(m1_sd_prepare(&io, claims, 24000000u, 8, &d) == M1_SD_UNCLAIMED);
        CHECK(!io.read && !io.write && !io.ctx && !m.sd_reads &&
              !m.dma_reads && !m.total_writes);
    }

    CHECK(m1_sd_bind(&io, required) == M1_SD_PASS);
    CHECK(io.read && io.write && io.ctx == (void *)M1_SD_BASE);

    init_ready(&m);
    m.invalidate_present_after = 1;
    io = (struct sd_io){(void *)M1_SD_BASE, sd_test_read, sd_test_write};
    CHECK(m1_sd_bind(&io, required) == M1_SD_NO_CARD);
    CHECK(!io.read && !io.write && !io.ctx && m.present_reads >= 2);

    init_ready(&m);
    io = (struct sd_io){(void *)M1_SD_BASE, sd_test_read, sd_test_write};
    m.sd[SDH_PRESENT / 4] = 0;
    CHECK(m1_sd_bind(&io, required) == M1_SD_NO_CARD);
    CHECK(!io.read && !io.write && !io.ctx);

    init_ready(&m);
    io = (struct sd_io){(void *)M1_SD_BASE, sd_test_read, sd_test_write};
    CHECK(m1_sd_prepare(&io, required, 24000000u, 8, &d) == M1_SD_PASS);
    CHECK(d.samples == M1_SD_STABLE_SAMPLES && d.planned_hz == 375000u &&
          d.expected_div == M1_SD_DIV_24);

    init_ready(&m);
    io = (struct sd_io){(void *)M1_SD_BASE, sd_test_read, sd_test_write};
    m.dma_status = 0;
    CHECK(m1_sd_prepare(&io, required, 24000000u, 3, &d) == M1_SD_DMA_WAIT);
    CHECK(d.samples == 3 && !io.read && !io.write && !io.ctx);

    init_ready(&m);
    m.dma_fail_after = 1;
    io = (struct sd_io){(void *)M1_SD_BASE, sd_test_read, sd_test_write};
    CHECK(m1_sd_prepare(&io, required, 24000000u, 8, &d) == M1_SD_DMA_WAIT);
    CHECK(d.samples == 8 && m.dma_reads >= 8 && !io.read && !io.write && !io.ctx);

    init_ready(&m);
    m.dma_fail_after = 3;
    io = (struct sd_io){(void *)M1_SD_BASE, sd_test_read, sd_test_write};
    CHECK(m1_sd_prepare(&io, required, 24000000u, 8, &d) == M1_SD_DMA_WAIT);
    CHECK(d.samples == M1_SD_STABLE_SAMPLES && m.dma_reads == 4 &&
          !io.read && !io.write && !io.ctx);

    init_ready(&m);
    io = (struct sd_io){(void *)M1_SD_BASE, sd_test_read, sd_test_write};
    m.sd[SDH_CLOCK / 4] = SDH_CLOCK_ON;
    CHECK(m1_sd_prepare(&io, M1_SD_EXCLUSIVE | M1_SD_DMA_STOPPED |
                        M1_SD_IDENT_BUS | M1_SD_DEVICE_MAPPING,
                        24000000u, 8, &d) == M1_SD_RATE);
    CHECK(!io.read && !io.write && !io.ctx);

    CHECK(m1_sd_source_hz(SDH_BASE_MHZ_MASK & (24u << SDH_BASE_MHZ_SHIFT),
                          M1_SD_SRC_24) == 24000000u);
    CHECK(m1_sd_source_hz(50u << SDH_BASE_MHZ_SHIFT, M1_SD_SRC_24) == 0);
    return 0;
}

#define M1_SD_MMIO_READ32 sd_test_read
#define M1_SD_MMIO_WRITE32 sd_test_write
#include "../bsp/sd/src/m1_sd.c"
