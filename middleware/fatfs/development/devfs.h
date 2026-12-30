#ifndef BETTERM1_DEVFS_H
#define BETTERM1_DEVFS_H

#include "bsp/blockdev.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Single, externally serialized owner of drive 0. No path supplied by host. */
#define DEVFS_LIMIT (1024u * 1024u)
enum devfs_result {
    DEVFS_OK, DEVFS_ARGUMENT, DEVFS_STATE, DEVFS_RANGE, DEVFS_VERIFY, DEVFS_IO
};
int devfs_mount(blockdev_t *dev);
int devfs_sync(void);
int devfs_unmount(void);
/* Fault teardown ONLY. Invalidates handles without claiming durable writes. */
void devfs_discard(void);
int devfs_size(uint32_t *size);
int devfs_free(uint64_t *bytes);
typedef int (*devfs_visit)(void *ctx, const char *name, uint32_t size, int directory);
int devfs_list(devfs_visit visit, void *ctx);
int devfs_read(uint32_t offset, uint8_t *data, uint32_t capacity, uint32_t *actual);
int devfs_replace(const uint8_t *data, uint32_t size, uint32_t crc32);
int devfs_create(const uint8_t *data, uint32_t size);
int devfs_append(const uint8_t *data, uint32_t size);
int devfs_delete(void);

/* Streaming transaction. First staged read seals the writer. */
int devfs_begin(void *ctx, uint32_t size);
int devfs_write(void *ctx, uint32_t offset, const uint8_t *data, uint32_t size);
int devfs_fetch(void *ctx, int staged, uint32_t offset, uint8_t *data,
                uint32_t capacity, uint32_t *actual);
int devfs_commit(void *ctx);
void devfs_abort(void *ctx);
#define DEVFS_SD_OPS_INIT {0, devfs_begin, devfs_write, devfs_fetch, devfs_commit, devfs_abort}

#ifdef __cplusplus
}
#endif
#endif
