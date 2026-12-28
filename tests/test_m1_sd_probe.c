#include <stdint.h>
#include "bsp/m1_sd_probe.h"
#include "bsp/m1_sd_config.h"
#include "bsp/m1_dma.h"
#include "bsp/sdhci.h"

struct fixture;
static struct fixture *current;
struct fixture {
    struct m1_sd_probe adapter;
    int owner_token;
    int grant, restore_error;
    unsigned acquire_calls, restore_calls, sd_reads, sd_writes, dma_reads;
    unsigned fail_dma_read;
    uint32_t sd[0x44 / 4];
    uint32_t dma_status;
};

uint32_t sd_probe_test_read(const volatile void *base, uint32_t offset);
void sd_probe_test_write(volatile void *base, uint32_t offset, uint32_t value);
uint32_t sd_probe_test_read(const volatile void *base, uint32_t offset)
{
    if ((uintptr_t)base == M1_SD_DMA_BASE && offset == M1_DMA_STATUS) {
        ++current->dma_reads;
        return current->dma_reads >= current->fail_dma_read && current->fail_dma_read
            ? 0 : current->dma_status;
    }
    if ((uintptr_t)base != M1_SD_BASE || (offset & 3u) || offset >= sizeof current->sd)
        return UINT32_MAX;
    ++current->sd_reads;
    return current->sd[offset / 4];
}
void sd_probe_test_write(volatile void *base, uint32_t offset, uint32_t value)
{
    if ((uintptr_t)base != M1_SD_BASE || (offset & 3u) || offset >= sizeof current->sd)
        return;
    ++current->sd_writes;
    current->sd[offset / 4] = value;
}

static int owner_acquire(void *ctx)
{
    if (ctx != &current->owner_token) return -9;
    ++current->acquire_calls;
    return current->grant;
}
static int owner_restore(void *ctx)
{
    if (ctx != &current->owner_token) return -9;
    ++current->restore_calls;
    return current->restore_error;
}

#define CHECK(x) do { if (!(x)) return __LINE__; } while (0)
#define M1_SD_MMIO_READ32 sd_probe_test_read
#define M1_SD_MMIO_WRITE32 sd_probe_test_write
#include "../bsp/sd/src/m1_sd.c"

static void init_ready(struct fixture *f)
{
    f->sd[SDH_PRESENT / 4] = SDH_CARD_STABLE;
    f->sd[SDH_CLOCK / 4] = SDH_CLOCK_ON | (M1_SD_DIV_24 << SDH_DIV_SHIFT);
    f->sd[SDH_ENABLE / 4] = M1_SD_REQUIRED_EVENTS;
    f->dma_status = M1_DMA_AVAILABLE;
}
static int init(struct fixture *f)
{
    *f = (struct fixture){0};
    current = f;
    return m1_sd_probe_init(&f->adapter, &f->owner_token, owner_acquire,
        owner_restore, M1_SD_EXCLUSIVE | M1_SD_DMA_STOPPED | M1_SD_IDENT_BUS |
        M1_SD_DEVICE_MAPPING, 24000000u, 8);
}

int main(void)
{
    uint8_t reference[512] = {0};
    struct fixture f;
    struct sd_probe_report report;

    CHECK(init(&f) == 0);
    init_ready(&f);
    f.grant = 1;
    report = sd_probe_sector(&f.adapter.probe, 1, 0, reference, 40, 8);
    CHECK(report.result == SD_PROBE_DENIED && report.recovery == SD_NOT_ACQUIRED);
    CHECK(f.acquire_calls == 1 && !f.restore_calls && !f.sd_reads && !f.sd_writes && !f.dma_reads);

    CHECK(init(&f) == 0);
    init_ready(&f);
    f.grant = -1;
    report = sd_probe_sector(&f.adapter.probe, 1, 0, reference, 40, 8);
    CHECK(report.result == SD_PROBE_DENIED && report.recovery == SD_OWNERSHIP_UNKNOWN);
    CHECK(f.adapter.probe.state == SD_PROBE_LOCKED && !f.restore_calls && !f.sd_reads);

    CHECK(init(&f) == 0);
    init_ready(&f);
    f.sd[SDH_PRESENT / 4] = 0;
    report = sd_probe_sector(&f.adapter.probe, 1, 0, reference, 40, 8);
    CHECK(report.result == SD_PROBE_DENIED && report.recovery == SD_NOT_ACQUIRED);
    CHECK(f.restore_calls == 1 && f.adapter.gate == M1_SD_NO_CARD);
    CHECK(f.adapter.recovery == SD_RESTORED);
    CHECK(f.adapter.probe.state == SD_PROBE_IDLE);

    CHECK(init(&f) == 0);
    init_ready(&f);
    f.sd[SDH_PRESENT / 4] = 0;
    f.restore_error = 1;
    report = sd_probe_sector(&f.adapter.probe, 1, 0, reference, 40, 8);
    CHECK(report.result == SD_PROBE_DENIED && report.recovery == SD_OWNERSHIP_UNKNOWN);
    CHECK(f.restore_calls == 1 && f.adapter.probe.state == SD_PROBE_LOCKED);

    CHECK(init(&f) == 0);
    init_ready(&f);
    f.fail_dma_read = 3;
    report = sd_probe_sector(&f.adapter.probe, 1, 0, reference, 40, 8);
    CHECK(report.result == SD_PROBE_DENIED && report.recovery == SD_NOT_ACQUIRED);
    CHECK(f.adapter.recovery == SD_RESTORED);
    CHECK(f.restore_calls == 1 && f.adapter.gate == M1_SD_DMA_WAIT);
    CHECK(f.adapter.probe.state == SD_PROBE_IDLE);

    CHECK(init(&f) == 0);
    init_ready(&f);
    report = sd_probe_sector(&f.adapter.probe, 1, 0, reference, 40, 8);
    CHECK(report.result == SD_PROBE_OPEN_FAILED && report.recovery == SD_RESTORED);
    CHECK(f.acquire_calls == 1 && f.restore_calls == 1 && f.sd_writes > 0);

    CHECK(init(&f) == 0);
    init_ready(&f);
    /* With no command-completion events, verify teardown after open failure. */
    report = sd_probe_sector(&f.adapter.probe, 1, 0, reference, 40, 8);
    CHECK(report.result == SD_PROBE_OPEN_FAILED && report.recovery == SD_RESTORED);
    CHECK(f.restore_calls == 1 && f.adapter.probe.state == SD_PROBE_IDLE);
    CHECK(f.adapter.controller_io.read == 0 && f.adapter.controller_io.write == 0);
    CHECK(f.adapter.probe.io.read != 0 && f.adapter.probe.io.write != 0);
    return 0;
}
