#ifndef BETTERM1_FATFS_DISKIO_H
#define BETTERM1_FATFS_DISKIO_H

#include "bsp/blockdev.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Bind physical drive 0, or pass NULL to detach. The caller owns the device.
 * Close open objects and unmount drive 0 before rebinding, and serialize all
 * access. Bind an initialized block device; this function does not probe it. */
void fatfs_diskio_bind(blockdev_t *dev);

#ifdef __cplusplus
}
#endif

#endif
