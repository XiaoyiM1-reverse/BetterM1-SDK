/* Host only. stdin seeds the sparse model; stdout carries YL frames. */
#include "bsp/m1_sd_owner.h"
#include "bsp/m1_sd_config.h"
#include "card_verify.h"
#include "fatfs_diskio.h"
#include "virtual_sd.h"
#include "yl_frame.h"
#include "ff.h"
#include "diskio.h"
#include <stdio.h>
#include <string.h>
#ifdef _WIN32
#include <fcntl.h>
#include <io.h>
#endif

#if !FF_FS_READONLY || defined(__arm__) || defined(__thumb__) || defined(_M_ARM)
#error CARD03 requires a read-only host build
#endif

#define CHECK(x) do { if (!(x)) { fprintf(stderr, "%d: %s\n", __LINE__, #x); return 1; } } while (0)
enum { ENTRY = 0x70, DATA, DONE };
enum mode { NORMAL, CANCEL, REMOVE, FAIL };
typedef struct {
    virtual_sd_t *sd;
    enum mode mode;
    uint16_t seq;
    uint32_t offset;
} stream;

static int check_owner(void)
{
    struct m1_sd_owner owner;
    struct sd_probe_evidence evidence;
    uint8_t reference[512] = {0};
    unsigned claims = M1_SD_EXCLUSIVE | M1_SD_DMA_STOPPED | M1_SD_IDENT_BUS | M1_SD_DEVICE_MAPPING;
    CHECK(!m1_sd_owner_init(&owner, claims, 24000000u, 8));
    CHECK(owner.state == M1_SD_OWNER_BLOCKED);
    struct sd_probe_report r = m1_sd_owner_probe_evidence(&owner, 2, 1, reference, 17, 4, &evidence);
    CHECK(r.result == SD_PROBE_DENIED && r.recovery == SD_NOT_ACQUIRED && r.transport == SD_INVALID);
    CHECK(owner.reason == M1_SD_OWNER_REASON_M1_HANDOFF_UNPROVEN);
    CHECK(owner.acquire_attempts == 1 && owner.refusals == 1 && !owner.unexpected_restore_calls);
    CHECK(!evidence.event_count && !evidence.events_dropped);
    CHECK(!owner.adapter.controller_io.read && !owner.adapter.controller_io.write);
    return 0;
}

static void le(uint8_t *p, uint64_t x, unsigned width)
{
    for (unsigned i = 0; i < width; ++i) p[i] = (uint8_t)(x >> (8*i));
}

static int emit(stream *s, uint8_t type, const uint8_t *payload, size_t len)
{
    uint8_t frame[YL_FRAME_MAX];
    size_t n = yl_frame_encode(frame, sizeof frame, type, s->seq, payload, len);
    if (!n || s->seq == UINT16_MAX) return 1;
    if (s->mode == NORMAL && fwrite(frame, 1, n, stdout) != n) return 1;
    ++s->seq;
    return 0;
}

static int visit(void *ctx, const char *name, uint32_t size, int dir)
{
    uint8_t p[YL_PAYLOAD_MAX];
    size_t n = strlen(name);
    if (n > sizeof p - 5) return 1;
    le(p, size, 4);
    p[4] = (uint8_t)dir;
    memcpy(p + 5, name, n);
    return emit(ctx, ENTRY, p, n + 5);
}

static int send_bytes(void *ctx, uint32_t off, const uint8_t *data, uint32_t n)
{
    stream *s = ctx;
    if (off != s->offset || !n || n > BLOCKDEV_SECTOR_SIZE) return 1;
    while (n) {
        uint8_t p[YL_PAYLOAD_MAX];
        uint32_t take = n > YL_PAYLOAD_MAX - 4 ? YL_PAYLOAD_MAX - 4 : n;
        if (s->mode == CANCEL && s->offset) return 1;
        le(p, s->offset, 4);
        memcpy(p + 4, data, take);
        if (emit(s, DATA, p, take + 4)) return 1;
        s->offset += take;
        data += take;
        n -= take;
    }
    if (!off && (s->mode == REMOVE || s->mode == FAIL))
        return virtual_sd_inject(s->sd, VSD_READ, 0, s->mode == REMOVE ? VSD_REMOVE : VSD_FAIL);
    return 0;
}

/* Only this isolated model builder can write. Each record is LE32 LBA + sector. */
static int seed(virtual_sd_t *sd)
{
    virtual_sd_session_t session;
    uint8_t record[4 + BLOCKDEV_SECTOR_SIZE];
    CHECK(!virtual_sd_open(sd, &session));
    for (unsigned i = 0; ; ++i) {
        size_t n = fread(record, 1, sizeof record, stdin);
        if (!n && feof(stdin) && !ferror(stdin)) break;
        CHECK(n == sizeof record && i < 4096);
        uint32_t lba = 0;
        for (unsigned j = 0; j < 4; ++j) lba |= (uint32_t)record[j] << (8*j);
        CHECK(!blockdev_write(&session.dev, lba, 1, record + 4));
    }
    CHECK(!blockdev_sync(&session.dev) && !sd->dirty);
    CHECK(!virtual_sd_close(&session));
    virtual_sd_set_readonly(sd, 1);
    return 0;
}

static int transfer(stream *s, uint32_t size, card_verify_report *r)
{
    virtual_sd_t *sd = s->sd;
    virtual_sd_session_t session;
    if (!sd->readonly || sd->dirty || sd->owner || !(disk_status(0) & STA_NODISK))
        return CARD_VERIFY_BUSY;
    if (virtual_sd_open(sd, &session)) return CARD_VERIFY_IO;
    uint32_t writes = sd->calls[VSD_WRITE], syncs = sd->calls[VSD_SYNC];
    int rc = card_verify_run(&session.dev, size, r, visit, send_bytes, s);
    int ready = !blockdev_status(&session.dev);
    if (virtual_sd_close(&session) || !(disk_status(0) & STA_NODISK) || !ready ||
        writes != sd->calls[VSD_WRITE] || syncs != sd->calls[VSD_SYNC]) return CARD_VERIFY_IO;
    if (rc != CARD_VERIFY_OK) return rc;
    if (size != s->offset || size != r->sent || size != r->file_bytes) return CARD_VERIFY_SIZE;
    uint8_t p[32];
    le(p, r->device_bytes, 8);
    le(p+8, r->data_bytes, 8);
    le(p+16, r->cluster_bytes, 4);
    le(p+20, r->entries, 4);
    le(p+24, r->file_bytes, 4);
    le(p+28, r->sent, 4);
    return emit(s, DONE, p, sizeof p) ? CARD_VERIFY_CANCELLED : CARD_VERIFY_OK;
}

static int run(virtual_sd_t *sd)
{
    virtual_sd_session_t other;
    card_verify_report r;
    stream s = {.sd = sd};
    CHECK(!seed(sd));
    uint32_t writes = sd->calls[VSD_WRITE], syncs = sd->calls[VSD_SYNC];
    virtual_sd_set_readonly(sd, 0);
    CHECK(transfer(&s, 513, &r) == CARD_VERIFY_BUSY);
    virtual_sd_set_readonly(sd, 1);
    CHECK(!virtual_sd_open(sd, &other));
    CHECK(transfer(&s, 513, &r) == CARD_VERIFY_BUSY && !s.seq && sd->owner == &other);
    CHECK(!virtual_sd_close(&other));
    virtual_sd_t second;
    CHECK(!virtual_sd_init(&second));
    CHECK(!virtual_sd_open(&second, &other));
    fatfs_diskio_bind(&other.dev);
    CHECK(transfer(&s, 513, &r) == CARD_VERIFY_BUSY && !s.seq && !sd->owner);
    CHECK(disk_status(0) == STA_PROTECT);
    fatfs_diskio_bind(NULL);
    uint8_t scratch[512] = {0};
    CHECK(!blockdev_write(&other.dev, 100, 1, scratch));
    CHECK(!virtual_sd_close(&other));
    virtual_sd_set_readonly(&second, 1);
    stream dirty = {.sd = &second};
    CHECK(second.dirty && transfer(&dirty, 513, &r) == CARD_VERIFY_BUSY && !dirty.seq);
    virtual_sd_destroy(&second);
    for (int mode = CANCEL; mode <= FAIL; ++mode) {
        stream fault = {.sd = sd, .mode = (enum mode)mode};
        int rc = transfer(&fault, 513, &r);
        CHECK(rc == (mode == CANCEL ? CARD_VERIFY_CANCELLED : CARD_VERIFY_IO));
        CHECK(fault.offset == (mode == CANCEL ? 124u : 512u));
        CHECK(r.sent == (mode == CANCEL ? 0u : 512u));
        CHECK(!sd->owner && (disk_status(0) & STA_NODISK));
        CHECK(sd->present == (mode != REMOVE));
        virtual_sd_set_present(sd, 1);
    }
    const uint32_t sizes[] = {0, 1, 511, 512, 513, 4096, 32768, 65537, 1048576};
    for (size_t i = 0; i < sizeof sizes / sizeof sizes[0]; ++i) {
        s.offset = 0;
        CHECK(transfer(&s, sizes[i], &r) == CARD_VERIFY_OK);
    }
    CHECK(!sd->owner && writes == sd->calls[VSD_WRITE] && syncs == sd->calls[VSD_SYNC]);
    CHECK(!fflush(stdout));
    return 0;
}

int main(void)
{
#ifdef _WIN32
    CHECK(_setmode(_fileno(stdin), _O_BINARY) != -1);
    CHECK(_setmode(_fileno(stdout), _O_BINARY) != -1);
#endif
    CHECK(!check_owner());
    virtual_sd_t sd;
    CHECK(!virtual_sd_init(&sd));
    int rc = run(&sd);
    virtual_sd_destroy(&sd);
    return rc;
}
