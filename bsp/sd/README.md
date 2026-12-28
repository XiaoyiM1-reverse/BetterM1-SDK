# SD 外设子树

本目录集中管理 SD 卡的板级适配、协议和离线模型。对外 `#include "bsp/m1_sd.h"` 等名字保持不变；链接 `BetterM1::BSP` 时会自动加入公开 include 目录。

| 位置 | 职责 |
| --- | --- |
| [`src/`](src/) | `m1_sd.c` 板级交接、`sd_poll.c` SDHC 轮询与轨迹、`m1_sd_probe.c` 单扇区接入、`sd_probe.c` 整扇区证据、`m1_sd_owner.c` SDK 自有拒绝式准入边界。 |
| [`include/bsp/`](include/bsp/) | 公共接口、配置与寄存器定义。 |
| [`model/`](model/) | 主机测试用模型：控制器、访问窗口、DMA 状态和隔离初始化；不链接进正式库。 |

[SD 配置与接口约定](../../docs/m1_sd_config.md) · [寄存器参考](../../docs/M1_SD.md) · [单扇区探针](../../docs/SD_PROBE.md) · [SDK 自有准入门槛](../../docs/M1_SD_OWNER.md)
