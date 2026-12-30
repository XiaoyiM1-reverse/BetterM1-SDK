#include "virtual_sd.h"
#include "devfs.h"
#include "yl_online.h"
#include "stream.h"

static virtual_sd_t card;
static virtual_sd_session_t session;
static const yl_sd_ops ops = DEVFS_SD_OPS_INIT;

/* Model the card being prepared before the read-only experiment. */
static int deny(void *ctx, uint32_t size) {
    (void)ctx; (void)size;
    return DEVFS_STATE;
}
static const yl_sd_ops read_ops = {0, deny, devfs_write, devfs_fetch, devfs_commit, devfs_abort};
static uint32_t writes;
int protect03(void) {
    yl_set_sd(NULL);
    if (devfs_unmount() || card.dirty || virtual_sd_close(&session)) return 1;
    virtual_sd_set_present(&card, 0);
    virtual_sd_set_present(&card, 1);
    virtual_sd_set_readonly(&card, 1);
    writes = card.calls[VSD_WRITE];
    if (virtual_sd_open(&card, &session) || devfs_mount(&session.dev)) return 2;
    yl_set_sd(&read_ops);
    return 0;
}
int no_writes03(void) {
    return card.readonly && card.calls[VSD_WRITE] == writes && !card.dirty;
}

int mount02(int fresh) {
    if (fresh && virtual_sd_init(&card)) return 1;
    if (virtual_sd_open(&card, &session) || devfs_mount(&session.dev)) return 2;
    yl_set_sd(&ops);
    return 0;
}
int unmount02(int last) {
    yl_stream_reset();
    yl_set_sd(NULL);
    if (devfs_unmount() || card.dirty || virtual_sd_close(&session)) return 1;
    virtual_sd_set_present(&card, 0);
    virtual_sd_set_present(&card, 1);
    if (last) virtual_sd_destroy(&card);
    return 0;
}
