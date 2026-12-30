#include "virtual_sd.h"
#include <stdlib.h>
#include <string.h>

enum {
    SS = BLOCKDEV_SECTOR_SIZE, SECTORS = 131072, RESERVED = 32,
    FAT_SIZE = 1024, CLUSTERS = SECTORS - RESERVED - 2 * FAT_SIZE
};
_Static_assert(SS == 512 && CLUSTERS >= 65525 && FAT_SIZE * SS / 4 >= CLUSTERS + 2,
               "FAT32 geometry");

/* Zero sectors are implicit. A pending replacement is linked once per LBA. */
struct vsd_image {
    uint8_t *stable[SECTORS], *pending[SECTORS];
    uint32_t changed[SECTORS];
};

static void put32(uint8_t *p, uint32_t x)
{
    for (unsigned i = 0; i < 4; ++i) p[i] = (uint8_t)(x >> (8 * i));
}

static int mirror(struct vsd_image *im, unsigned a, unsigned b, const uint8_t *src)
{
    im->stable[a] = malloc(SS);
    im->stable[b] = malloc(SS);
    if (!im->stable[a] || !im->stable[b]) return BLOCKDEV_IO;
    memcpy(im->stable[a], src, SS);
    memcpy(im->stable[b], src, SS);
    return BLOCKDEV_OK;
}

static int format(struct vsd_image *im)
{
    uint8_t buf[SS] = {0};
    memcpy(buf, "\xeb\x58\x90MSWIN4.1", 11);
    buf[12] = 2; /* 512 bytes per sector */
    buf[13] = 1; /* one sector per cluster */
    buf[14] = RESERVED;
    buf[16] = 2;
    buf[21] = 0xf8;
    buf[24] = 63;
    buf[26] = 255;
    put32(buf + 32, SECTORS);
    put32(buf + 36, FAT_SIZE);
    put32(buf + 44, 2); /* root cluster */
    buf[48] = 1;
    buf[50] = 6;
    buf[64] = 0x80;
    buf[66] = 0x29;
    put32(buf + 67, 0x424d3102);
    memcpy(buf + 71, "NO NAME    FAT32   ", 19);
    buf[510] = 0x55;
    buf[511] = 0xaa;
    if (mirror(im, 0, 6, buf)) return BLOCKDEV_IO;

    memset(buf, 0, SS);
    put32(buf, 0x41615252);
    put32(buf + 484, 0x61417272);
    put32(buf + 488, CLUSTERS - 1);
    put32(buf + 492, 3);
    put32(buf + 508, 0xaa550000);
    if (mirror(im, 1, 7, buf)) return BLOCKDEV_IO;

    memset(buf, 0, SS);
    put32(buf, 0x0ffffff8);
    put32(buf + 4, 0x0fffffff);
    put32(buf + 8, 0x0fffffff);
    return mirror(im, RESERVED, RESERVED + FAT_SIZE, buf);
}

static void drain(virtual_sd_t *sd, int commit)
{
    struct vsd_image *im = sd->image;
    while (sd->dirty) {
        uint32_t n = im->changed[--sd->dirty];
        if (commit) {
            free(im->stable[n]);
            im->stable[n] = im->pending[n];
        } else {
            free(im->pending[n]);
        }
        im->pending[n] = NULL;
    }
}

void virtual_sd_destroy(virtual_sd_t *sd)
{
    if (!sd || !sd->image) return;
    if (sd->owner) virtual_sd_close(sd->owner);
    drain(sd, 0);
    for (unsigned n = 0; n < SECTORS; ++n) free(sd->image->stable[n]);
    free(sd->image);
    *sd = (virtual_sd_t){0};
}

int virtual_sd_init(virtual_sd_t *sd)
{
    if (!sd) return BLOCKDEV_INVALID;
    *sd = (virtual_sd_t){.operation = VSD_OP_COUNT, .present = 1};
    sd->image = calloc(1, sizeof(*sd->image));
    if (!sd->image || format(sd->image)) {
        virtual_sd_destroy(sd);
        return BLOCKDEV_IO;
    }
    return BLOCKDEV_OK;
}

void virtual_sd_set_present(virtual_sd_t *sd, int present)
{
    if (!sd || !sd->image) return;
    sd->present = !!present;
    if (!present) {
        if (sd->owner) sd->owner->removed = 1;
        drain(sd, 0);
    }
}

void virtual_sd_set_readonly(virtual_sd_t *sd, int readonly)
{
    if (sd) sd->readonly = !!readonly;
}

int virtual_sd_inject(virtual_sd_t *sd, vsd_op_t op, uint32_t skip, vsd_fault_t fault)
{
    if (!sd || !sd->image || (unsigned)op >= VSD_OP_COUNT ||
        (fault != VSD_FAIL && fault != VSD_REMOVE)) return BLOCKDEV_INVALID;
    sd->operation = op;
    sd->skip = skip;
    sd->fault = fault;
    return BLOCKDEV_OK;
}

void virtual_sd_clear_fault(virtual_sd_t *sd)
{
    if (sd) sd->operation = VSD_OP_COUNT;
}

static int attempt(virtual_sd_session_t *s, vsd_op_t op)
{
    virtual_sd_t *sd = s->media;
    if (!sd || sd->owner != s || !sd->present || s->removed) return BLOCKDEV_IO;
    ++sd->calls[op];
    if (sd->operation == op) {
        if (!sd->skip) {
            virtual_sd_clear_fault(sd);
            if (sd->fault == VSD_REMOVE) virtual_sd_set_present(sd, 0);
            return BLOCKDEV_IO;
        }
        --sd->skip;
    }
    return BLOCKDEV_OK;
}

static int status(void *ctx) { return attempt(ctx, VSD_STATUS); }

static int flush(void *ctx)
{
    virtual_sd_session_t *s = ctx;
    int rc = attempt(s, VSD_SYNC);
    if (rc) return rc;
    drain(s->media, 1);
    ++s->media->syncs;
    return BLOCKDEV_OK;
}

static int read_sector(void *ctx, uint32_t n, uint8_t *dst)
{
    virtual_sd_session_t *s = ctx;
    int rc = attempt(s, VSD_READ);
    if (rc) return rc;
    if (n >= SECTORS) return BLOCKDEV_RANGE;
    struct vsd_image *im = s->media->image;
    const uint8_t *p = im->pending[n] ? im->pending[n] : im->stable[n];
    if (p) memcpy(dst, p, SS);
    else memset(dst, 0, SS);
    return BLOCKDEV_OK;
}

static int write_sector(void *ctx, uint32_t n, const uint8_t *src)
{
    virtual_sd_session_t *s = ctx;
    int rc = attempt(s, VSD_WRITE);
    if (rc) return rc;
    if (n >= SECTORS) return BLOCKDEV_RANGE;
    if (s->media->readonly) return BLOCKDEV_READONLY;
    struct vsd_image *im = s->media->image;
    if (!im->pending[n]) {
        im->pending[n] = malloc(SS);
        if (!im->pending[n]) return BLOCKDEV_IO;
        im->changed[s->media->dirty++] = n;
    }
    memcpy(im->pending[n], src, SS);
    return BLOCKDEV_OK;
}

int virtual_sd_open(virtual_sd_t *sd, virtual_sd_session_t *s)
{
    static const blockdev_ops_t ops = {read_sector, write_sector, flush, status};
    if (!sd || !sd->image || !s) return BLOCKDEV_INVALID;
    if (!sd->present || sd->owner) return BLOCKDEV_IO;
    int rc = blockdev_init(&s->dev, &ops, s, SECTORS);
    if (rc) return rc;
    s->media = sd;
    s->removed = 0;
    sd->owner = s;
    return BLOCKDEV_OK;
}

int virtual_sd_close(virtual_sd_session_t *s)
{
    if (!s || !s->media || s->media->owner != s) return BLOCKDEV_INVALID;
    s->media->owner = NULL;
    s->media = NULL;
    return BLOCKDEV_OK;
}
