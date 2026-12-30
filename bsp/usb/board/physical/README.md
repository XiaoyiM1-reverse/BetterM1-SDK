# M1 USB 板级后端

[API](include/bsp/m1_usb_physical.h) · [实现](m1_usb_physical.c) · [时序、资源与限制](../../../../docs/M1_USB_BOARD.md)

仅用于 ARM926EJ-S 特权 ARM 状态。该后端要求外部明确授予资源，并继承已运行的 Timer5，不执行完整 SoC 冷启动。构建需引入 `core/include`、`bsp/usb/fotg210/include` 和本目录 `include`。
