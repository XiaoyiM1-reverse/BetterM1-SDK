#include "card_verify.h"
#include "virtual_sd.h"
#include "ff.h"
#include "diskio.h"
#include <stdio.h>
#include <string.h>

#define CHECK(x) do { if (!(x)) { fprintf(stderr, "line %d: %s\n", __LINE__, #x); return 1; } } while (0)

enum { DATA = 32 + 2 * 1024, EOC = 0x0fffffff };

static void put32(uint8_t *p, uint32_t value)
{
    for (unsigned i = 0; i < 4; ++i) p[i] = (uint8_t)(value >> (8 * i));
}

static void entry(uint8_t *p, const char *name, uint8_t cluster, uint32_t size, uint8_t attr)
{
    memcpy(p, name, 11);
    p[11] = attr;
    p[26] = cluster;
    put32(p + 28, size);
}

/* Only the host virtual image builder has a write phase. */
static int seed(virtual_sd_session_t *session)
{
    blockdev_t *d = &session->dev;
    uint8_t b[512];
    CHECK(!blockdev_read(d, 32, 1, b));
    put32(b + 3 * 4, EOC);
    put32(b + 4 * 4, 9);
    put32(b + 9 * 4, EOC);
    CHECK(!blockdev_write(d, 32, 1, b));
    CHECK(!blockdev_write(d, 32 + 1024, 1, b));
    memset(b, 0, sizeof b);
    entry(b, "BETTERM1   ", 3, 0, AM_DIR);
    CHECK(!blockdev_write(d, DATA, 1, b));
    entry(b, ".          ", 3, 0, AM_DIR);
    entry(b + 32, "..         ", 0, 0, AM_DIR);
    entry(b + 64, "F0000513BIN", 4, 513, AM_ARC);
    entry(b + 96, "F0000000BIN", 0, 0, AM_ARC);
    entry(b + 128, "F0000001BIN", 0, 0, AM_ARC); /* deliberate mismatch */
    CHECK(!blockdev_write(d, DATA + 1, 1, b));
    for (unsigned i = 0; i < sizeof b; ++i) b[i] = (uint8_t)i;
    CHECK(!blockdev_write(d, DATA + 2, 1, b));
    b[0] = 0xa7;
    CHECK(!blockdev_write(d, DATA + 7, 1, b));
    CHECK(!blockdev_sync(d));
    return 0;
}

typedef struct {
    unsigned listed, bytes;
    int cancel;
} capture;

static int visit(void *ctx, const char *name, uint32_t size, int directory)
{
    capture *c = ctx;
    static const char *const names[] = {"F0000513.BIN", "F0000000.BIN", "F0000001.BIN"};
    CHECK(!directory && c->listed < 3 && strcmp(names[c->listed], name) == 0);
    CHECK(size == (c->listed ? 0u : 513u));
    ++c->listed;
    return 0;
}

static int send_bytes(void *ctx, uint32_t offset, const uint8_t *bytes, uint32_t count)
{
    capture *c = ctx;
    CHECK(c->listed == 3 && offset == c->bytes && count == (offset ? 1u : 512u));
    for (unsigned i = 0; i < count; ++i) CHECK(bytes[i] == (offset ? 0xa7 : (uint8_t)i));
    if (c->cancel && offset) return 1;
    c->bytes += count;
    return 0;
}

int main(void)
{
    virtual_sd_t sd;
    virtual_sd_session_t session;
    card_verify_report r;
    capture c = {0};
    CHECK(!virtual_sd_init(&sd));
    CHECK(!virtual_sd_open(&sd, &session));
    CHECK(!seed(&session));
    virtual_sd_set_readonly(&sd, 1);
    uint32_t writes = sd.calls[VSD_WRITE], syncs = sd.calls[VSD_SYNC];
#define RUN(n) card_verify_run(&session.dev, n, &r, visit, send_bytes, &c)
    CHECK(RUN(2) == CARD_VERIFY_ARGUMENT);
    CHECK(RUN(513) == CARD_VERIFY_OK);
    CHECK(c.bytes == 513 && r.sent == 513 && r.entries == 3 && r.file_bytes == 513);
    CHECK(r.device_bytes == 131072u * 512 && r.cluster_bytes == 512);
    CHECK(r.data_bytes == (131072u - DATA) * 512 && (disk_status(0) & STA_NODISK));
    c = (capture){0};
    CHECK(RUN(0) == CARD_VERIFY_OK && !c.bytes && !r.sent);
    c = (capture){0};
    CHECK(RUN(1) == CARD_VERIFY_SIZE && !c.bytes);
    c = (capture){0};
    CHECK(RUN(512) == CARD_VERIFY_MISSING && !c.bytes);
    c = (capture){.cancel = 1};
    CHECK(RUN(513) == CARD_VERIFY_CANCELLED && r.sent == 512 && (disk_status(0) & STA_NODISK));
    CHECK(!virtual_sd_inject(&sd, VSD_READ, 0, VSD_FAIL));
    CHECK(RUN(513) == CARD_VERIFY_IO && (disk_status(0) & STA_NODISK));
    CHECK(sd.calls[VSD_WRITE] == writes && sd.calls[VSD_SYNC] == syncs);
    CHECK(!virtual_sd_close(&session));
    virtual_sd_destroy(&sd);
    return 0;
}
