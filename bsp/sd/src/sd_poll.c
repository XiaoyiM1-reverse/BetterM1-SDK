#include "bsp/sd_poll.h"
#include "bsp/sdhci.h"
#include "bsp/sd_trace.h"

enum { COMPLETE=1, TRANSFER=2, WRITE_READY=16, READ_READY=32 };
enum { R1=0x1a, R1B=0x1b, R2=9, R3=2, DATA=0x20 };
enum { WRITE_ALLOWED=0xb0000u, WRITE_BUFFER_ENABLED=0x400u };

static void trace_event(struct sd_trace_log *trace, uint32_t kind, uint32_t flags,
                        uint32_t cmd, uint32_t arg, uint32_t response,
                        uint32_t status, uint32_t samples, uint32_t outcome)
{
    if (!trace) return;
    if (!trace->events || trace->count >= trace->capacity) {
        ++trace->dropped;
        return;
    }
    trace->events[trace->count++] = (struct sd_trace_event){
        kind, flags, cmd, arg, response, status, samples, outcome
    };
}

void sd_trace_reset(struct sd_trace_log *log)
{
    if (!log) return;
    log->count = 0;
    log->dropped = 0;
}

static int wait_for(const struct sd_io *io, uint32_t event, uint32_t *left,
                    struct sd_trace_log *trace, uint32_t cmd, uint32_t arg)
{
    const uint32_t before = *left;
    uint32_t last = 0;
    int rc = SD_TIMEOUT;
    while (*left) {
        --*left;
        uint32_t s = io->read(io->ctx, SDH_STATUS);
        last = s;
        if (s & 0x80u) { rc = SD_CARD; goto done; } /* removal wins over completion */
        if (s & 0xffff8000u) {
            if (s & 0x220000u) rc = SD_CRC;
            else if (s & 0x110000u) rc = SD_TIMEOUT;
            else rc = SD_HOST;
            goto done;
        }
        if (!event) {
            if (s & (COMPLETE | TRANSFER | WRITE_READY | READ_READY | 0xcu)) { rc = SD_HOST; goto done; }
            if (!(io->read(io->ctx, SDH_PRESENT) & 7u)) { rc = SD_OK; goto done; }
        } else if (s & event) {
            if (event == READ_READY && !(io->read(io->ctx, SDH_PRESENT) & 0x800u))
                continue;
            if (event == WRITE_READY) {
                uint32_t present = io->read(io->ctx, SDH_PRESENT);
                if ((present & WRITE_ALLOWED) != WRITE_ALLOWED) { rc = SD_CARD; goto done; }
                if (!(present & WRITE_BUFFER_ENABLED)) continue;
            }
            io->write(io->ctx, SDH_STATUS, event); /* W1C only our event */
            rc = SD_OK;
            goto done;
        }
    }
done:
    trace_event(trace, SD_TRACE_WAIT, event, cmd, arg, last, 0,
                before - *left, (uint32_t)rc);
    return rc;
}

static int issue(const struct sd_io *io, uint32_t cmd, uint32_t arg,
                 uint32_t flags, uint32_t *left, uint32_t *response,
                 struct sd_trace_log *trace)
{
    const uint32_t before = *left;
    uint32_t captured = 0;
    int rc = wait_for(io, 0, left, trace, 0, 0);
    if (rc) return rc;
    /* Never launch a transaction with no budget for its completion. */
    if (*left < (cmd == 24 ? 5u : (flags & DATA) ? 3u : flags == R1B ? 2u : 1u)) return SD_TIMEOUT;
    if (flags & DATA) io->write(io->ctx, SDH_BLOCK, 0x10200u);
    io->write(io->ctx, SDH_ARG, arg);
    io->write(io->ctx, SDH_ISSUE, (cmd << 24) | (flags << 16) | (cmd == 17 ? 0x10u : 0u));
    rc = wait_for(io, COMPLETE, left, trace, cmd, arg);
    if (!rc) {
        captured = io->read(io->ctx, SDH_RESP);
        if (response) *response = captured;
        if (flags == R1B) rc = wait_for(io, TRANSFER, left, trace, cmd, arg);
    }
    trace_event(trace, SD_TRACE_COMMAND, flags, cmd, arg, captured, 0,
                before - *left, (uint32_t)rc);
    return rc;
}

static int open_hc(struct sd_card *card, const struct sd_io *io, uint32_t sectors,
                   uint32_t budget, struct sd_trace_log *trace, int verify_capacity)
{
    if (!card) return SD_INVALID;
    card->rca = 0;
    if (!io || !io->read || !io->write || (!sectors && !verify_capacity)) return SD_INVALID;
    trace_event(trace, SD_TRACE_OPEN_BEGIN, 0, 0, sectors, 0, budget, 0, 0);
    uint32_t r;
    int rc = issue(io, 0, 0, 0, &budget, 0, trace);
    if (rc) return rc;
    rc = issue(io, 8, 0x1aa, R1, &budget, &r, trace);
    if (rc) return rc;
    if ((r & 0xfff) != 0x1aa) return SD_CARD;
    do {
        rc = issue(io, 55, 0, R1, &budget, &r, trace);
        if (rc) return rc;
        if ((r & 0xfff9e028u) != 0x20) return SD_CARD;
        rc = issue(io, 41, 0x40ff8000, R3, &budget, &r, trace);
        if (rc) return rc;
    } while (!(r & 0x80000000u));
    if (!(r & 0x40000000u) || !(r & 0xff8000)) return SD_CARD;
    rc = issue(io, 2, 0, R2, &budget, 0, trace);
    if (rc) return rc;
    rc = issue(io, 3, 0, R1, &budget, &r, trace);
    if (rc) return rc;
    uint32_t rca = r & 0xffff0000u;
    if (!rca || (r & 0xe000)) return SD_CARD;
    if (verify_capacity) {
        rc = issue(io, 9, rca, R2, &budget, 0, trace);
        if (rc) return rc;
        /* SDHCI strips the low CRC/end byte: RESP1 starts at CSD bit 40,
           RESP3 at bit 104. C_SIZE is bits 69:48, structure is 127:126. */
        uint32_t mid = io->read(io->ctx, SDH_RESP1);
        uint32_t top = io->read(io->ctx, SDH_RESP3);
        uint32_t units = ((mid >> 8) & 0x3fffffu) + 1u;
        rc = ((top >> 22) & 3u) != 1u ? SD_CARD :
             (units > (UINT32_MAX >> 10) || (sectors &&
              ((sectors & 1023u) || (sectors >> 10) != units))) ? SD_RANGE : SD_OK;
        trace_event(trace, SD_TRACE_CSD, 0, 9, rca, mid, top, 0, (uint32_t)rc);
        if (rc) return rc;
        sectors = units << 10;
    }
    rc = issue(io, 7, rca, R1B, &budget, &r, trace);
    if (rc) return rc;
    if (r & 0xfff9e008u) return SD_CARD;
    rc = issue(io, 13, rca, R1, &budget, &r, trace);
    if (rc) return rc;
    if ((r & 0xfff9ff08u) != 0x900) return SD_CARD;
    card->io = io;
    card->sectors = sectors;
    card->rca = rca;
    return SD_OK;
}

int sd_open_hc_traced(struct sd_card *card, const struct sd_io *io, uint32_t sectors,
                      uint32_t budget, struct sd_trace_log *trace)
{
    return open_hc(card, io, sectors, budget, trace, 0);
}

int sd_open_hc_verified(struct sd_card *card, const struct sd_io *io, uint32_t sectors,
                        uint32_t budget, struct sd_trace_log *trace)
{
    if (!sectors) return SD_INVALID;
    return open_hc(card, io, sectors, budget, trace, 1);
}

int sd_open_hc_discover(struct sd_card *card, const struct sd_io *io,
                        uint32_t budget, struct sd_trace_log *trace)
{
    return open_hc(card, io, 0, budget, trace, 1);
}

int sd_read_sector_traced(struct sd_card *card, uint32_t lba, uint8_t *dst,
                          uint32_t budget, struct sd_trace_log *trace)
{
    if (!card || !card->rca || !dst) return SD_INVALID;
    if (lba >= card->sectors) return SD_RANGE;
    const struct sd_io *io = card->io;
    trace_event(trace, SD_TRACE_READ_BEGIN, 0, 0, lba, 0, budget, 0, 0);
    uint32_t r;
    int rc = issue(io, 17, lba, R1 | DATA, &budget, &r, trace);
    if (!rc && (r & 0xfff9e008u)) rc = SD_CARD;
    if (!rc) rc = wait_for(io, READ_READY, &budget, trace, 17, lba);
    if (!rc) {
        for (unsigned i = 0; i < 512; i += 4) {
            uint32_t word = io->read(io->ctx, SDH_FIFO);
            for (unsigned j = 0; j < 4; ++j) dst[i+j] = word >> (8*j);
        }
        trace_event(trace, SD_TRACE_DATA, 512, 17, lba, 0, 0, 0, 0);
        rc = wait_for(io, TRANSFER, &budget, trace, 17, lba);
    }
    if (rc) card->rca = 0;
    return rc;
}

int sd_open_hc(struct sd_card *card, const struct sd_io *io, uint32_t sectors, uint32_t budget)
{
    return sd_open_hc_traced(card, io, sectors, budget, 0);
}

int sd_read_sector(struct sd_card *card, uint32_t lba, uint8_t *dst, uint32_t budget)
{
    return sd_read_sector_traced(card, lba, dst, budget, 0);
}

int sd_write_sector(struct sd_card *card, uint32_t lba, const uint8_t *src, uint32_t budget)
{
    if (!card || !card->rca || !src || !card->io || !card->io->read || !card->io->write)
        return SD_INVALID;
    if (lba >= card->sectors) return SD_RANGE;
    if (budget < 6u) return SD_TIMEOUT;
    const struct sd_io *io = card->io;
    if (!(io->read(io->ctx, SDH_ENABLE) & WRITE_READY)) return SD_HOST;
    uint32_t r;
    int rc = SD_CARD;
    /* Present: card inserted, stable, and write-protect switch deasserted. */
    if ((io->read(io->ctx, SDH_PRESENT) & WRITE_ALLOWED) == WRITE_ALLOWED)
        rc = issue(io, 24, lba, R1 | DATA, &budget, &r, 0);
    if (!rc && (r & 0xfff9e008u)) rc = SD_CARD;
    if (!rc) rc = wait_for(io, WRITE_READY, &budget, 0, 24, lba);
    if (!rc) {
        for (unsigned i = 0; i < 512; i += 4) {
            uint32_t word = 0;
            for (unsigned j = 0; j < 4; ++j) word |= (uint32_t)src[i+j] << (8*j);
            io->write(io->ctx, SDH_FIFO, word);
        }
        rc = wait_for(io, TRANSFER, &budget, 0, 24, lba);
    }
    while (!rc) {
        rc = issue(io, 13, card->rca, R1, &budget, &r, 0);
        if (rc) break;
        uint32_t status = r & 0xfff9ff08u;
        if (status == 0x900u) return SD_OK;
        if (status != 0xe00u && status != 0x800u) rc = SD_CARD;
    }
    card->rca = 0;
    return rc;
}
