# SD 外设子树

本目录集中管理 SD 卡的板级适配、协议、块设备和主机模型。链接 `BetterM1::BSP` 时会自动加入公开 include 目录，可使用 `#include "bsp/m1_sd.h"` 等公共头文件。

## 块设备与 PIO

[块设备接口](include/bsp/blockdev.h) 在已初始化且由调用方独占的卡上提供 512 字节扇区访问，可作为 FAT32 读取的块设备后端。多扇区读取逐扇区发出 CMD17；写入接口逐扇区发出 CMD24，不使用原生多块命令或 DMA。实板多扇区写入和异常恢复尚未得到验证。批量操作遇错即停，不重试或回滚；`completed` 记录已成功传输的连续扇区数，写命令发出后失败的目标扇区内容不确定。

已初始化的 M1 Host 可使用 [PIO 辅助接口](include/bsp/m1_sd_pio.h)。调用方须先取得端口所有权，保存 CLOCK、ENABLE 和 SIGNAL，调用 `m1_pio_arm` 后确认 SIGNAL、STATUS 均为零，且 ENABLE 覆盖所需事件。读所需掩码为 `0x007F0023`，读写为 `0x007F0033`，均不要求 bit 15。确认空闲后调用 `m1_pio_start_clock`，等待时钟稳定并核对读回；传输结束后确认空闲，再调用 `m1_pio_restore_clock` 并恢复配置，最后恢复 SIGNAL。任何失败均须走清理路径。辅助接口不替代初始化、所有权检查或故障恢复。

## 目录结构

| 位置 | 职责 |
| --- | --- |
| [`src/`](src/) | 板级预检、SDHC 轮询与诊断、块设备、单扇区校验和 SDK 独占准入。 |
| [`include/bsp/`](include/bsp/) | 公共接口、配置与寄存器定义。 |
| [`model/`](model/) | 主机测试用模型：控制器、访问窗口、DMA 状态和隔离初始化；不链接进正式库。 |

[SD 配置与接口约定](../../docs/M1_SD_CONFIG.md) · [寄存器参考](../../docs/M1_SD.md) · [单扇区校验接口](../../docs/SD_PROBE.md) · [独占会话与准入条件](../../docs/M1_SD_OWNER.md)
