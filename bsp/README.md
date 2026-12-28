# 公共 BSP

MAIN 与 YILoader 共用的板级支持代码。

| 位置 | 职责 |
| --- | --- |
| `./` | 驱动实现：`m1_sd.c` 适配 M1 硬件，`sd_poll.c` 处理 SD 卡协议、轮询读取与可选的固定容量轨迹，`m1_sd_probe.c` 将显式板级交接回调接入单扇区探针；`sd_probe.c` 提供整扇区原始数据的证据输出；`m1_sd_owner.c` 是 SDK 自有的拒绝式准入对象，尚无真实交接后端。 |
| [`include/bsp/`](include/bsp/) | 公共接口、板级配置与寄存器定义。 |
| [`timer/`](timer/) | 32 位计数源、回绕与限次轮询，见 [Timer](../docs/M1_TIMER.md)。 |
| [`include/bsp/m1_mmio.h`](include/bsp/m1_mmio.h) | [32 位寄存器访问](../docs/M1_MMIO.md)，由 SD 和 DMA1 状态接口共用。 |
| [`model/`](model/) | 测试用控制器模型，不参与真机固件构建。 |

[SD 配置与接口约定](../docs/m1_sd_config.md) · [寄存器参考](../docs/M1_SD.md)
