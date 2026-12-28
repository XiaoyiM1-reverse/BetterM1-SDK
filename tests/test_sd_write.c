#include "bsp/sd_poll.h"
#include "bsp/sdhci.h"

#define CHECK(x) do { if (!(x)) return __LINE__; } while (0)
enum mode { NORMAL, PROGRAMMING, LOCKED, DISABLED, STALE, BAD_R1, FALSE_READY,
            NO_READY, LATE_CRC, REMOVED, NO_DONE, CARD_BUSY, BAD_STATUS };
struct host {
    enum mode mode;
    uint32_t status, resp, block, arg, words, writes, checks, pos, bad;
    uint8_t block_data[512];
};

static uint32_t reg_read(void *ctx, uint32_t reg)
{
    struct host *h = ctx;
    switch (reg) {
    case SDH_ENABLE: return h->mode == DISABLED ? 0 : 16;
    case SDH_PRESENT: return (h->mode == LOCKED ? 0x30000 : 0xb0000) |
        ((h->status & 16) && h->mode != FALSE_READY ? 0x400 : 0);
    case SDH_STATUS: return h->status;
    case SDH_RESP: return h->resp;
    default: ++h->bad; return 0;
    }
}

static void reg_write(void *ctx, uint32_t reg, uint32_t val)
{
    struct host *h = ctx;
    switch (reg) {
    case SDH_STATUS: h->status &= ~val; return;
    case SDH_ARG: h->arg = val; return;
    case SDH_BLOCK: h->block = val; return;
    case SDH_FIFO:
        if (h->writes != 1 || h->status || h->pos >= 512) break;
        for (unsigned j=0;j<4;++j) h->block_data[h->pos++] = val >> (8*j);
        ++h->words;
        if (h->pos == 512) {
            h->status = h->mode == NO_DONE ? 0 : h->mode == LATE_CRC ? 0x208002 :
                        h->mode == REMOVED ? 0x82 : 2;
        }
        return;
    case SDH_ISSUE:
        if (h->status) break;
        if (val == 0x183a0000 && h->arg == 2 && h->block == 0x10200 && !h->writes) {
            ++h->writes;
            h->status = h->mode == NO_READY ? 1 : 17;
            h->resp = h->mode == BAD_R1 ? 0x04000000 : 0;
            return;
        }
        if (val == 0x0d1a0000 && h->arg == 0xabcd0000 && h->words == 128) {
            ++h->checks;
            h->status = 1;
            h->resp = h->mode == CARD_BUSY || (h->mode == PROGRAMMING && h->checks == 1)
                      ? 0xe00 : h->mode == BAD_STATUS ? 0x4000900 : 0x900;
            return;
        }
        break;
    }
    ++h->bad;
}

int main(void)
{
    static const int result[] = { SD_OK, SD_OK, SD_CARD, SD_HOST, SD_HOST, SD_CARD,
        SD_TIMEOUT, SD_TIMEOUT, SD_CRC, SD_CARD, SD_TIMEOUT, SD_TIMEOUT, SD_CARD };
    uint8_t src[512];
    for (unsigned i=0;i<512;++i) src[i] = (uint8_t)(i*7u + i/256u);
    for (unsigned mode=NORMAL;mode<=BAD_STATUS;++mode) {
        struct host h = {0};
        h.mode = (enum mode)mode;
        const struct sd_io io = {&h, reg_read, reg_write};
        struct sd_card card = {&io, 3, 0xabcd0000};
        CHECK(sd_write_sector(&card, 3, src, 32) == SD_RANGE);
        CHECK(sd_write_sector(&card, 2, src, 5) == SD_TIMEOUT);
        CHECK(!h.writes && !h.checks && card.rca);
        if (mode == STALE) h.status = 16;
        CHECK(sd_write_sector(&card, 2, src, mode == NORMAL ? 6 : 24) == result[mode]);
        CHECK(!h.bad && h.writes == (mode < LOCKED || mode > STALE));
        CHECK(h.words == ((mode < LOCKED || mode > NO_READY) ? 128u : 0u));
        if (h.words) for (unsigned i=0;i<512;++i) CHECK(h.block_data[i] == src[i]);
        if (mode == NORMAL || mode == PROGRAMMING) CHECK(card.rca && h.checks == mode+1);
        else if (mode != DISABLED) CHECK(!card.rca);
    }
    return 0;
}
