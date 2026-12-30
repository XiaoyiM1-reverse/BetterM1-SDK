# M1 physical USB device controller candidate

This is an ARM926/M1 **MMIO** backend for vendored TinyUSB 0.21, not the SDK USB
model. It is single-rhport, device-only, full/high-speed and polling-only. It
supports EP0, bulk OUT `01`, bulk IN `82`, and interrupt IN `83`. The application
must not advertise remote wakeup, SOF-dependent services, or isochronous endpoints.
The module uses one 512-byte, 32-byte-aligned static non-cacheable DMA buffer and
four software endpoint states; no ISR, heap, or unrestricted wait is used.

## Calling contract

1. Establish board ownership and enable the running millisecond timebase *before*
   `tusb_init`. Keep the original USB driver out and controller IRQ physically
   masked. Run TinyUSB and DCD in one serial task; `dcd_m1_poll()` is called before
   `tud_task_ext(0, false)`. A false result is terminal for that session.
2. On every path after attempting initialization, call `dcd_m1_quiesce()` before
   TinyUSB deinit, powering off the board USB block, or returning to the loader.
   If it returns false, quarantine the still-mapped ELF and clocks. The stop code
   disconnects, waits at most 100 ms / 200,000 iterations for the owned VDMA to
   report completion and START idle, then checks for any other reported activity.
   It does not claim an abort based on a reset pulse or on elapsed time. A DMA
   failure, pre-existing activity, or unowned completion taints that session.

## Evidence and live prerequisites

With `M1_DCD_EXPERIMENTAL_ALIAS` unset or zero (the normal build), `dcd_init`
returns false before reaching MMIO. The one-shot engineering profile opts in
to the hypotheses below; this is not proof of hardware compatibility.

| Candidate behavior | Evidence and checks required on M1 |
| --- | --- |
| EP0 SETUP/OUT via VDMA; IN data using VDMA; address write then `CX_DONE` | `workbench/docs/boot04/usb_pipeline_spec.md` §§1–3; in OEM 3.2-f2, `2ECD00`, `2EDD08`, and `2ECF40`. Confirm SETUP status drops after consuming the packet, EP0 OUT byte count `CX[30:24]` (including 64), CX_END W0C behavior, an actual status handshake at the previous address and subsequent use of the programmed address. `CX_DONE` and a VDMA completion are distinct. |
| Controller, global mask, and VDMA | `usb_ctrl.md`, `usb_dma.md`, `usb_pipeline_spec.md` §§3–4; additional OEM `2EC7B0..2EC814` sets `100[5]`, writes `114=1`, sets `330[0]`, writes `32C=1F0000`. Confirm PHY bit0 really gates attachment, negotiated FS/HS speed matches the active descriptors and endpoint configuration, `100[2]` and per-group masks suppress CPU IRQ without suppressing raw polling status, and enable/disable RMW preserves unrelated state. |
| FIFO and interrupt status semantics | `usb_pipeline_spec.md` §§2,4 and OEM snapshot writeback to `328`, one-hot writes to `14C`, per-EP clear at `150/154`. Confirm actual ACK polarity and reserved-bit safety, DONE and ERROR bits, FIFO OUT readiness/count (including ZLP), IN FIFO-empty after actual packet retirement, status at reset/suspend/resume, and `83` notification support. |
| DMA address/cache and interconnect | `usb_dma.md` shows OEM address handling, not that an arbitrary CPU alias is a VDMA address. Require the actual, full aligned ELF `.bss` bounce interval to be noncacheable at its `0x4...` VMA, exclusively owned, free of cached synonyms/dirty lines, and VDMA-reachable at the **same numeric address**. The code checks CPU address range and alignment but those checks do not establish the hardware mapping. Confirm normal ordered MMIO and required coherency; ARM926 drain orders CPU writes, not external DMA. |
| Receive completion and shutdown | Confirm that DONE + START clear + ordered MMIO read assures RAM visibility and irrevocable completion for that command, and that disconnected, disabled FIFOs and VDMA do not create any late bus master access. Confirm behavior when reset or SETUP interrupts an active command. The driver waits for positive completion or fails closed rather than inventing an abort protocol. |

This backend was cross-compiled offline; no device was operated. Full-speed
enumeration, data echo, on-wire ACK, PHY/VBUS behavior, and return to OEM are not
established by the compilation. No watch­dog is reconfigured from this module:
watchdog ownership and the fail-stop policy belong to the board/loader.
