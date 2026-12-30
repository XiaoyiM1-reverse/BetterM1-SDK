# 公共 BSP

面向 M1 的板级支持代码。

| 位置 | 职责 |
| --- | --- |
| [`sd/`](sd/README.md) | SD 外设子树：板级适配、SDHC 轮询、块设备、扇区校验和独占准入。 |
| [`sd/src/`](sd/src/) | SD 板级适配、协议和块设备实现。 |
| [`sd/include/bsp/`](sd/include/bsp/) | SD 公共接口、配置、结果结构及寄存器定义。 |
| [`sd/model/`](sd/model/) | SD 控制器、窗口、DMA 状态及隔离初始化模型，不参与真机固件构建。 |
| [`usb/`](usb/README.md) | USB 设备控制器、板级接口与测试模型。 |
| [`usb/src/`](usb/src/) | 注入式 USB 控制器后端，管理端点、FIFO、VDMA 和事件。 |
| [`usb/include/bsp/`](usb/include/bsp/) | USB 控制器公共接口与状态定义。 |
| [`usb/board/`](usb/board/README.md) | 资源归属、会话期限、FOTG210 寄存器辅助函数与 CDC 请求分类。 |
| [`usb/model/`](usb/model/) | 主机端控制器模型与故障注入，不参与交叉构建。 |
| [`memory/`](memory/README.md) | 地址别名、区域范围与所有权检查。 |
| [`cache/`](cache/README.md) | [ARM926 缓存维护](../docs/ARM926_CACHE.md)顺序验证，供主机测试使用。 |
| [`watchdog/`](watchdog/) | [看门狗](../docs/M1_WATCHDOG.md)能力查询与离线模型。 |
| [`include/bsp/`](include/bsp/) | 跨外设的公共接口：[MMIO](../docs/M1_MMIO.md)、[DMA1](include/bsp/m1_dma.h) 与 [Timer](include/bsp/m1_timer.h) 定义。 |
| [`timer/`](timer/) | 32 位计数源、回绕与限次轮询，见 [Timer](../docs/M1_TIMER.md)。 |

**SD**：[配置与接口约定](../docs/M1_SD_CONFIG.md) · [寄存器参考](../docs/M1_SD.md)

**USB**：[控制器与 DCD](../docs/USB_DCD.md) · [PHY](../docs/M1_USB_PHY.md) · [CDC 生命周期](../docs/CDC_LIFECYCLE.md) · [USB 日志](../services/usb_log/README.md)
