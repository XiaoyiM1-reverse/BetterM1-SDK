# 公共 BSP

面向 M1 的板级支持代码。

| 位置 | 职责 |
| --- | --- |
| [`sd/`](sd/README.md) | SD 外设子树：板级适配、SDHC 轮询、块设备、扇区校验和独占准入。 |
| [`sd/src/`](sd/src/) | SD 板级适配、协议和块设备实现。 |
| [`sd/include/bsp/`](sd/include/bsp/) | SD 公共接口、配置、结果结构及寄存器定义。 |
| [`sd/model/`](sd/model/) | SD 控制器、窗口、DMA 状态及隔离初始化模型，不参与真机固件构建。 |
| [`include/bsp/`](include/bsp/) | 跨外设的公共接口：[MMIO](../docs/M1_MMIO.md)、[DMA1](include/bsp/m1_dma.h) 与 [Timer](include/bsp/m1_timer.h) 定义。 |
| [`timer/`](timer/) | 32 位计数源、回绕与限次轮询，见 [Timer](../docs/M1_TIMER.md)。 |

[SD 配置与接口约定](../docs/m1_sd_config.md) · [寄存器参考](../docs/M1_SD.md)
