#ifndef BETTERM1_VIRTUAL_SD_H
#define BETTERM1_VIRTUAL_SD_H

#include "bsp/blockdev.h"

/* Host-only. Serialize all calls and retire every slice before session reuse. */
typedef enum { VSD_READ, VSD_WRITE, VSD_SYNC, VSD_STATUS, VSD_OP_COUNT } vsd_op_t;
typedef enum { VSD_FAIL, VSD_REMOVE } vsd_fault_t;
typedef struct virtual_sd virtual_sd_t;
typedef struct {
    blockdev_t dev;
    virtual_sd_t *media;
    int removed;
} virtual_sd_session_t;

struct virtual_sd {
    struct vsd_image *image;
    virtual_sd_session_t *owner;
    int present, readonly;
    uint32_t calls[VSD_OP_COUNT], syncs, dirty;
    vsd_op_t operation;
    vsd_fault_t fault;
    uint32_t skip;
};

/* Creates an empty 64 MiB FAT32 superfloppy. Destroy after closing. */
int virtual_sd_init(virtual_sd_t *sd);
void virtual_sd_destroy(virtual_sd_t *sd);
int virtual_sd_open(virtual_sd_t *sd, virtual_sd_session_t *session);
/* Not a flush: dirty sectors survive close, not removal. */
int virtual_sd_close(virtual_sd_session_t *session);
void virtual_sd_set_present(virtual_sd_t *sd, int present);
void virtual_sd_set_readonly(virtual_sd_t *sd, int readonly);
/* Replace the previous one-shot fault. Skip N matching callback attempts. */
int virtual_sd_inject(virtual_sd_t *sd, vsd_op_t op, uint32_t skip, vsd_fault_t fault);
void virtual_sd_clear_fault(virtual_sd_t *sd);

#endif
