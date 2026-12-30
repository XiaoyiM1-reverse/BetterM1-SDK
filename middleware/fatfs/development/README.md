# DevFS: single-owner FAT32 development slot

Link `BetterM1::DevFS` with `BETTERM1_FATFS=ON`, `BETTERM1_DEVFS=ON` and
`BETTERM1_FATFS_READONLY=OFF`. Uses SDK FatFs R0.16 through the existing diskio
adapter. No formatting, card initialization, controller takeover or physical
write enablement. The caller supplies an initialized, exclusively owned
`blockdev_t` and holds it until teardown. Drive 0 is global: do not interleave
other FatFs users, reenter from a visitor, or call from interrupt context.

1. `devfs_mount(dev)` registers, mounts immediately, requires FAT32, creates
   `0:/BETTERM1` as needed and restores `TEST.BAK` when `TEST.ELF` is absent.
   A failed initial mount unwinds registration and binding.
2. Only `TEST.ELF` is published. Reserve `TEST.TMP` and `TEST.BAK` exclusively
   for this module. No host-supplied path. `devfs_create` requires absence;
   `devfs_append` copies the old file to staging before adding bytes;
   `devfs_replace` checks an IEEE CRC-32. Final length is 1..1048576 bytes.
   `devfs_read` allows a short read at EOF, rejects offsets beyond EOF.
   `devfs_size` returns `DEVFS_STATE` for a missing file. `devfs_free` reports
   FatFs free bytes (FSInfo may be cached); `devfs_list` includes reserved
   entries and stops when the visitor returns nonzero. Copy names in the
   callback if needed. `devfs_delete` removes backup and temporary files before
   the published file to prevent resurrection. Rename is internal to commit.
3. Streaming: `devfs_begin` → sequential `devfs_write` → optional staged
   `devfs_fetch` → `devfs_commit`. First staged read or commit seals the
   complete file by syncing, closing and remounting to invalidate the shared
   FatFs sector window. Commit rereads length and CRC before any rename.
   On error call `devfs_abort`; it is also the disconnect path. When using
   YL02, bind `static const yl_sd_ops ops = DEVFS_SD_OPS_INIT; yl_set_sd(&ops);`
   after mount. The loader additionally checks the expected SHA-256 over
   staged reads. Unbind with `yl_set_sd(NULL)` before unmounting.
4. `devfs_sync` flushes the active writer and issues CTRL_SYNC. `devfs_unmount`
   requires idle state, syncs the medium, deregisters and unbinds. A failed
   disk operation latches a fault: stop I/O, invalidate with `devfs_discard`,
   retire the block device and recover the medium separately. Discard is not
   a successful flush, close, or permission to hand media back to another user.

Commit moves the previous file to `TEST.BAK` and then renames `TEST.TMP` to
`TEST.ELF`. Backup persists through the next staging operation, so allow room
for all three. An orphan temporary file is never published automatically.
FAT32 offers no atomic replace: on an ambiguous rename or sync error, the old
bytes may be under the backup name and the new file may already be visible.
Recovery prefers an existing live name. Torn sectors, broken chains and media
that acknowledge writes before persistence require independent recovery.

## Offline verification

From the SDK root, with an optional sibling loader checkout:

```sh
cmake -S middleware/fatfs/development -B build/devfs -DDEVFS_ONLINE_DIR=../YILoader/loader/online
cmake --build build/devfs --config Release --target test_devfs
ctest --test-dir build/devfs -C Release -V -R '^devfs$'
```

Omit the `-DDEVFS_ONLINE_DIR` argument for SDK-only tests. The 64 MiB virtual
card exercises actual FAT32 metadata and removal during read, write, sync and
the second rename, plus corruption of staged readback. It models loss of
unsynced sectors, not partial sector persistence. Optional protocol tests call
the actual request dispatcher directly, not a UART or USB device.

ARM926EJ-S GCC `-Os -marm -ffreestanding -fstack-usage`: DevFS object alone
3342 bytes text/rodata, 1128 B BSS including the 512 B copy buffer, largest
individual static frame 88 B (not cumulative). No heap. Append and verification
are synchronous and linear; published random access reopens and seeks each
time. Budget watchdog service and timeouts in the owning loop and backend
before deployment; board timing, stack high-water mark and power are unmeasured.
