# ELF execution candidate

This directory contains the smallest paired offline candidate for the D2/f2
read-only path. `build.py` emits `M1PLUS.BIN`, `TEST.ELF`, and `MANIFEST.json`
under `BetterM1-Labs/out/elf-exec-card/<tag>/`.

The D2 task reads FAT32 `TEST.ELF`, validates both PT_LOAD segments, rebuilds
the isolated image, and returns to the OEM before posting its report. Its
physical execution gate is deliberately fail-closed. The candidate records
`physical_slot_proven=false` and `imb_e0_e7_proven=false`, so it never calls
the loaded entry on a camera.

The offline test calls the existing ARM926 hosted loader trampoline with this
candidate's exact `TEST.ELF`. It proves module entry, return value, log output,
stack and register restoration in Unicorn. It does not prove a physical slot,
MMU/FCSE permissions, cache aliases, external synchronization, DMA quiescence,
or safe camera handoff.
