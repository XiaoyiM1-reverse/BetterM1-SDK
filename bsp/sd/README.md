# SD 外设子树

已初始化的 M1 Host 可使用 [PIO 借用辅助接口](include/bsp/m1_sd_pio.h)。调用方先取得端口所有权，保存 CLOCK、ENABLE、SIGNAL，调用 `m1_pio_arm` 后确认 SIGNAL 和 STATUS 为零，ENABLE 覆盖所选事件。确认空闲后调用 `m1_pio_start_clock`，等待时钟稳定并核对读回；传输结束确认空闲后 `m1_pio_restore_clock`，恢复配置，最后恢复 SIGNAL。任何失败均须走清理路径。该接口不替代冷初始化或所有权检查。

2026-12-29：3.2-f2 RW5 实机单次 CMD17/CMD24、读回及恢复通过。CLOCK `0x000c0003 → 0x000c0007 → 0x000c0003`，ENABLE `0x007f00f3`。读写要求 `0x007f0033`，不要求 bit 15。记录来自提取接口前的实验版本，不代表多块或异常恢复已实测。

本目录集中管理 SD 卡的板级适配、协议和离线模型。对外 `#include "bsp/m1_sd.h"` 等名字保持不变；链接 `BetterM1::BSP` 时会自动加入公开 include 目录。

| 位置 | 职责 |
| --- | --- |
| [`src/`](src/) | `m1_sd.c` 板级交接、`sd_poll.c` SDHC 轮询与轨迹、`m1_sd_probe.c` 单扇区接入、`sd_probe.c` 整扇区证据、`m1_sd_owner.c` SDK 自有拒绝式准入边界。 |
| [`include/bsp/`](include/bsp/) | 公共接口、配置与寄存器定义。 |
| [`model/`](model/) | 主机测试用模型：控制器、访问窗口、DMA 状态和隔离初始化；不链接进正式库。 |

[SD 配置与接口约定](../../docs/m1_sd_config.md) · [寄存器参考](../../docs/M1_SD.md) · [单扇区探针](../../docs/SD_PROBE.md) · [SDK 自有准入门槛](../../docs/M1_SD_OWNER.md)
