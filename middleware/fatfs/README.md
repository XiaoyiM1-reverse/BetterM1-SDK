# BetterM1 FatFs integration

Link SDK clients to `BetterM1::FatFs`. The default build supports reads and
writes. Configure with `-DBETTERM1_FATFS_READONLY=ON` to remove FatFs write APIs
and the `disk_write` adapter at compile time; the option is propagated to
clients so their `ff.h` declarations and structures match the library.

1. Initialize a Storage block device (whole disk or partition slice).
2. Call `fatfs_diskio_bind(dev)` and `f_mount(&fs, "0:", 1)`.
3. Close all files and directories, check write/sync/close results, and call
   `f_mount(NULL, "0:", 0)` before `fatfs_diskio_bind(NULL)` or replacing the device.

The device is caller-owned and must outlive all mounted filesystem objects.
Calls that bind/unbind and access the filesystem must be externally serialized;
the adapter is not callable from interrupts. The profile uses one physical
drive, 512-byte sectors, 32-bit LBAs, short 8.3 names (CP437), and no exFAT,
formatting, or RTC callbacks. FAT32 is supported; upstream FAT12/16 support is
unchanged. Writable builds use the fixed timestamp 2025-01-01 00:00:00 and tiny
mode shares one 512-byte sector window across files on the volume.

Freestanding clients must supply `memcmp`, `memcpy`, `memset` and `strchr`,
and link the compiler runtime for integer division (e.g. `libgcc` on ARM).
