#include <stdint.h>
#include "bsp/m1_sd_probe.h"
#include "bsp/m1_sd_config.h"
#include "bsp/m1_dma.h"
#include "bsp/sdhci.h"

#define CHECK(x) do { if (!(x)) return __LINE__; } while (0)

enum run_mode {
    RUN_MATCH,
    RUN_MISMATCH,
    RUN_READ_CRC,
    RUN_RESTORE_FAILURE
};

struct fixture {
    struct m1_sd_probe adapter;
    int owner_token;
    enum run_mode mode;
    unsigned acquired;
    unsigned restored;
    unsigned sd_reads;
    unsigned sd_writes;
    unsigned dma_reads;
    unsigned commands[16];
    unsigned command_count;
    uint32_t argument;
    uint32_t response;
    uint32_t status;
    uint32_t present;
    uint32_t fifo_position;
    uint8_t card_sector[512];
    int owned;
    int access_without_owner;
    int bad_protocol;
};

static struct fixture *current;

uint32_t sd_probe_test_read(const volatile void *base, uint32_t offset);
void sd_probe_test_write(volatile void *base, uint32_t offset, uint32_t value);

static int owner_acquire(void *ctx)
{
    if (ctx != &current->owner_token) return -1;
    ++current->acquired;
    current->owned = 1;
    return 0;
}

static int owner_restore(void *ctx)
{
    if (ctx != &current->owner_token || !current->owned) return -1;
    ++current->restored;
    current->owned = 0;
    return current->mode == RUN_RESTORE_FAILURE;
}

uint32_t sd_probe_test_read(const volatile void *base, uint32_t offset)
{
    uintptr_t address = (uintptr_t)base;
    if (address == M1_SD_DMA_BASE && offset == M1_DMA_STATUS) {
        ++current->dma_reads;
        if (!current->owned) current->access_without_owner = 1;
        return M1_DMA_AVAILABLE;
    }
    if (address != M1_SD_BASE || (offset & 3u) || offset > SDH_CAPS) {
        current->bad_protocol = 1;
        return UINT32_MAX;
    }
    if (!current->owned) current->access_without_owner = 1;
    ++current->sd_reads;
    switch (offset) {
    case SDH_STATUS: return current->status;
    case SDH_PRESENT: return current->present;
    case SDH_RESP: return current->response;
    case SDH_FIFO: {
        if (current->fifo_position + 4u > sizeof current->card_sector) {
            current->bad_protocol = 1;
            return UINT32_MAX;
        }
        uint32_t word = 0;
        for (unsigned i = 0; i < 4; ++i)
            word |= (uint32_t)current->card_sector[current->fifo_position++] << (i * 8u);
        if (current->fifo_position == sizeof current->card_sector) {
            current->status = 2u;
            current->present &= ~0x800u;
        }
        return word;
    }
    default: return 0;
    }
}

static uint32_t command_response(unsigned command)
{
    switch (command) {
    case 8: return 0x1aau;
    case 55: return 0x20u;
    case 41: return 0xc0ff8000u;
    case 3: return 0xabcd0000u;
    case 13: return 0x900u;
    default: return 0;
    }
}

void sd_probe_test_write(volatile void *base, uint32_t offset, uint32_t value)
{
    if ((uintptr_t)base != M1_SD_BASE || (offset & 3u) || offset > SDH_CAPS) {
        current->bad_protocol = 1;
        return;
    }
    if (!current->owned) current->access_without_owner = 1;
    ++current->sd_writes;
    if (offset == SDH_STATUS) {
        current->status &= ~value;
        return;
    }
    if (offset == SDH_ARG) {
        current->argument = value;
        return;
    }
    if (offset == SDH_ISSUE) {
        unsigned command = value >> 24;
        if (current->command_count >= sizeof current->commands / sizeof current->commands[0]) {
            current->bad_protocol = 1;
            return;
        }
        current->commands[current->command_count++] = command;
        current->response = command_response(command);
        current->status = 1u;
        if (command == 7u) current->status |= 2u;
        if (command == 17u) {
            if (value != 0x113a0010u || current->argument != 1u) {
                current->bad_protocol = 1;
                current->status = 0x8000u;
                return;
            }
            if (current->mode == RUN_READ_CRC) {
                current->status = 0x20000u;
                return;
            }
            current->fifo_position = 0;
            current->present |= 0x800u;
            current->status |= 32u;
        }
        return;
    }
    if (offset != SDH_BLOCK) current->bad_protocol = 1;
}

static int run_case(enum run_mode mode)
{
    static const unsigned expected_commands[] = {0, 8, 55, 41, 2, 3, 7, 13, 17};
    struct fixture f = {0};
    uint8_t reference[512];
    struct sd_probe_evidence evidence;
    const unsigned claims = M1_SD_EXCLUSIVE | M1_SD_DMA_STOPPED |
                            M1_SD_IDENT_BUS | M1_SD_DEVICE_MAPPING;

    current = &f;
    f.mode = mode;
    f.present = SDH_CARD_STABLE;
    f.status = 0;
    for (unsigned i = 0; i < sizeof reference; ++i) {
        reference[i] = (uint8_t)(i * 37u + 0x29u);
        f.card_sector[i] = reference[i];
    }
    if (mode == RUN_MISMATCH) {
        f.card_sector[17] ^= 0x80u;
        f.card_sector[511] ^= 0x01u;
    }
    CHECK(m1_sd_probe_init(&f.adapter, &f.owner_token, owner_acquire, owner_restore,
        claims, 24000000u, 8u) == 0);
    struct sd_probe_report report = sd_probe_sector_evidence(
        &f.adapter.probe, 2u, 1u, reference, 40u, 8u, &evidence);
    CHECK(f.acquired == 1u && f.restored == 1u && !f.owned);
    CHECK(!f.access_without_owner && !f.bad_protocol);
    CHECK(f.command_count == sizeof expected_commands / sizeof expected_commands[0]);
    for (unsigned i = 0; i < f.command_count; ++i)
        CHECK(f.commands[i] == expected_commands[i]);
    CHECK(evidence.event_count == (mode == RUN_READ_CRC ? 30u : 33u));
    CHECK(evidence.events_dropped == 0u);
    CHECK(f.fifo_position == (mode == RUN_READ_CRC ? 0u : 512u));
    if (mode == RUN_MATCH) {
        CHECK(report.result == SD_PROBE_MATCH && report.recovery == SD_RESTORED);
        CHECK(report.transport == SD_OK && report.first_diff == 512u && !report.differences);
        CHECK(sd_probe_passed(&report));
        for (unsigned i = 0; i < 512u; ++i) {
            CHECK(evidence.sector[i] == reference[i]);
            CHECK(evidence.reference[i] == reference[i]);
        }
    } else if (mode == RUN_MISMATCH) {
        CHECK(report.result == SD_PROBE_MISMATCH && report.recovery == SD_RESTORED);
        CHECK(report.transport == SD_OK && report.first_diff == 17u && report.differences == 2u);
        CHECK(!sd_probe_passed(&report));
    } else if (mode == RUN_READ_CRC) {
        CHECK(report.result == SD_PROBE_READ_FAILED && report.recovery == SD_RESTORED);
        CHECK(report.transport == SD_CRC && report.first_diff == 512u && !report.differences);
        CHECK(!sd_probe_passed(&report));
    } else {
        CHECK(report.result == SD_PROBE_MATCH && report.recovery == SD_RESTORE_FAILED);
        CHECK(report.transport == SD_OK && report.first_diff == 512u && !report.differences);
        CHECK(!sd_probe_passed(&report));
        CHECK(f.adapter.probe.state == SD_PROBE_LOCKED);
    }
    return 0;
}

/* This wrapper supplies preflight-only register values while retaining the
 * command/FIFO model above for protocol traffic. */
static uint32_t preflight_aware_read(const volatile void *base, uint32_t offset)
{
    uintptr_t address = (uintptr_t)base;
    if (address == M1_SD_DMA_BASE && offset == M1_DMA_STATUS) {
        ++current->dma_reads;
        if (!current->owned) current->access_without_owner = 1;
        return M1_DMA_AVAILABLE;
    }
    if (address == M1_SD_BASE) {
        switch (offset) {
        case SDH_CLOCK: return SDH_CLOCK_ON | (M1_SD_DIV_24 << SDH_DIV_SHIFT);
        case SDH_ENABLE: return M1_SD_REQUIRED_EVENTS;
        case SDH_HOST: case SDH_HOST2: case SDH_SIGNAL: return 0;
        case SDH_STATUS: return current->status;
        case SDH_PRESENT: return current->present;
        default: break;
        }
    }
    return sd_probe_test_read(base, offset);
}

int main(void)
{
    /* The adapter's compiled m1_sd.c hooks must use preflight_aware_read. */
    int rc = run_case(RUN_MATCH);
    if (rc) return rc;
    rc = run_case(RUN_MISMATCH);
    if (rc) return rc;
    rc = run_case(RUN_READ_CRC);
    if (rc) return rc;
    return run_case(RUN_RESTORE_FAILURE);
}

#define M1_SD_MMIO_READ32 preflight_aware_read
#define M1_SD_MMIO_WRITE32 sd_probe_test_write
#include "../bsp/sd/src/m1_sd.c"
