#include "fatfs_diskio.h"

#include <stddef.h>
#include <stdint.h>

#include "ff.h"
#include "diskio.h"

_Static_assert(FF_MIN_SS == BLOCKDEV_SECTOR_SIZE &&
               FF_MAX_SS == BLOCKDEV_SECTOR_SIZE, "sector size mismatch");
_Static_assert(sizeof(LBA_t) == sizeof(uint32_t), "blockdev requires 32-bit LBA");
_Static_assert(sizeof(UINT) <= sizeof(uint32_t), "blockdev requires 32-bit count");

static blockdev_t *bound_dev;

void fatfs_diskio_bind(blockdev_t *dev)
{
    bound_dev = dev;
}

DSTATUS disk_status(BYTE pdrv)
{
    if (pdrv != 0 || bound_dev == NULL) {
        return STA_NOINIT | STA_NODISK;
    }
    if (blockdev_status(bound_dev) != 0) {
        return STA_NOINIT;
    }
#if FF_FS_READONLY
    return STA_PROTECT;
#else
    return 0;
#endif
}

DSTATUS disk_initialize(BYTE pdrv)
{
    /* SDK Storage takes care of hardware initialization before binding. */
    return disk_status(pdrv);
}

static DRESULT translate_result(int rc)
{
    switch (rc) {
    case 0:
        return RES_OK;
    case BLOCKDEV_INVALID:
    case BLOCKDEV_RANGE:
        return RES_PARERR;
    case BLOCKDEV_READONLY:
        return RES_WRPRT;
    default:
        return RES_ERROR;
    }
}

static DRESULT check_transfer(BYTE pdrv, const void *buff, LBA_t sector, UINT count)
{
    uint32_t capacity;

    if (pdrv != 0 || buff == NULL || count == 0) {
        return RES_PARERR;
    }
    if (disk_status(pdrv) & STA_NOINIT) {
        return RES_NOTRDY;
    }
    capacity = blockdev_count(bound_dev);
    if (sector >= capacity || count > capacity - sector) {
        return RES_PARERR;
    }
    return RES_OK;
}

DRESULT disk_read(BYTE pdrv, BYTE *buff, LBA_t sector, UINT count)
{
    DRESULT rc = check_transfer(pdrv, buff, sector, count);
    if (rc != RES_OK) {
        return rc;
    }
    return translate_result(blockdev_read(bound_dev, sector, count, buff));
}

#if !FF_FS_READONLY
DRESULT disk_write(BYTE pdrv, const BYTE *buff, LBA_t sector, UINT count)
{
    DRESULT rc = check_transfer(pdrv, buff, sector, count);
    if (rc != RES_OK) {
        return rc;
    }
    return translate_result(blockdev_write(bound_dev, sector, count, buff));
}
#endif

DRESULT disk_ioctl(BYTE pdrv, BYTE cmd, void *buff)
{
    if (pdrv != 0) {
        return RES_PARERR;
    }
    if (disk_status(pdrv) & STA_NOINIT) {
        return RES_NOTRDY;
    }
    if (cmd != CTRL_SYNC && buff == NULL) {
        return RES_PARERR;
    }

    switch (cmd) {
    case CTRL_SYNC:
#if FF_FS_READONLY
        /* This build never queues writes, so there is nothing to flush. */
        return RES_OK;
#else
        return translate_result(blockdev_sync(bound_dev));
#endif
    case GET_SECTOR_COUNT:
        *(LBA_t *)buff = blockdev_count(bound_dev);
        return RES_OK;
    case GET_SECTOR_SIZE:
        *(WORD *)buff = BLOCKDEV_SECTOR_SIZE;
        return RES_OK;
    case GET_BLOCK_SIZE:
        *(DWORD *)buff = 1; /* Erase block geometry is not exposed by blockdev. */
        return RES_OK;
    default:
        return RES_PARERR;
    }
}
