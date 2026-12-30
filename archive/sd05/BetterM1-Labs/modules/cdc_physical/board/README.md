# 3.2-f2 · USB terminal board profile

| Parameter | Contract |
|---|---|
| Default | No MMIO. Entry returns −1. |
| `--oneshot` | Experimental, not hardware qualified. No cable at launch. No return after clock changes. |
| Entry | SVC ARM, IRQ/FIQ initially enabled; sampled OEM USB mode and storage guards clear; USB clock bit 6 off. Recheck after masking IRQ/FIQ. These samples do not prove all peripheral DMA stopped. |
| Time | Inherited channel 5, control B71B0010/B71B0050, assumed 12 MHz modulo 12,000,000. Test progress before and after masking. No watchdog service. |
| Power | Candidate f2 clock sequence, 2 ms settle, require gate readback and no reported VDMA activity before controller reset. PHY soft disconnect, reset then polling. No OEM interrupt registration. |
| Exit | Pre-admission failure can return; after takeover, stop or timeout ends in terminal wait. No OEM recovery or hot reconnect. Power cycle required. |

IRQ masking stops ordinary CPU task progress, not autonomous bus masters. VDMA alias, reset/ACK polarity, real speed detection, timer rate and watchdog expiry are unverified. An early reset, frozen display or failure to enumerate is possible. No real camera or SD card was accessed during build.
