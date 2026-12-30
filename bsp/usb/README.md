# USB 设备控制器

以下介绍默认合成后端。另见 [FOTG210](fotg210/README.md)、[物理适配](board/physical/README.md)及[寄存器模型](model_fotg210/README.md)。

控制器后端通过调用方注入的接口访问设备。板级辅助函数不执行上电、复位或控制器接管。模型地址与事件位不可直接用于实板。

| CMake 目标 | 接口与实现 | 用途 |
|---|---|---|
| `BetterM1::USB` | [m1_usb.h](include/bsp/m1_usb.h) · [实现](src/m1_usb.c) | 端点、FIFO、VDMA 与事件管理 |
| `BetterM1::USBBoard` | [板级约束](board/README.md) · [公共头](board/include/bsp/) | 资源准入与会话控制 |
| `BetterM1::USBModel` | [模型与测试](model/) | 非交叉构建的模拟后端 |

启用 `BETTERM1_USB=ON` 或 `BETTERM1_TINYUSB=ON` 构建上述组件。后者同时启用 [TinyUSB 与 CDC](../../middleware/tinyusb/README.md)；再启用 `BETTERM1_LOG=ON` 可构建 [USBLog](../../services/usb_log/README.md)。

## 板级参考

- [FOTG210 偏移及 DAR 辅助函数](board/include/bsp/m1_fotg210.h) · [控制器参考与实测边界](../../docs/USB_DCD.md) · [PHY](../../docs/M1_USB_PHY.md)
- [会话限制](board/include/bsp/m1_usb_session.h) · [CDC 请求分类](board/include/bsp/m1_cdc_status.h) · [控制线与背压](../../docs/CDC_LIFECYCLE.md)
