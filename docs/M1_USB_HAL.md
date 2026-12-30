# USB HAL · 单实例轮询

## 构建与依赖

默认 `BETTERM1_USB_BACKEND=LEGACY_MODEL`。显式设置 `BETTERM1_TINYUSB=ON`、`BETTERM1_USB_BACKEND=FOTG210`、`BETTERM1_USB_VID` 和 `BETTERM1_USB_PID`。应用链接 `BetterM1::Echo` 或 `BetterM1::CDC`，仅选择一份 DCD。板级代码在 ARM GNU 下另链接 `BetterM1::USBPhysical`；主机提供 `BetterM1::FOTG210Model`。选择物理后端不自动上电。`BETTERM1_TRACE=ON` 独立启用追踪。USBLog 当前只接合成后端。

## 接口契约

[HAL 表](../bsp/usb/fotg210/include/bsp/m1_usb_hal.h)由 [m1_fotg_bind](../bsp/usb/fotg210/include/bsp/m1_fotg_dcd.h) 接收。上下文和所有回调在整个会话中保持有效，前台串行，不允许重入。

| 接口 | 参数与要求 |
|---|---|
| read32 / write32 | 窗口相对字节偏移，32 位对齐；外层必须先确保时钟及访问权 |
| now_ms | 无符号毫秒差计时，失效返回 false；继承时基的采样限制见[板级说明](M1_USB_BOARD.md) |
| dma_map | 32 B 对齐、整段 512 B、独占、地址不回绕；物理适配仅支持非缓存槽 |
| dma_prepare / dma_complete | 布尔方向为设备读 RAM；整槽同步，失败保留资源 |
| barrier | 提交前保证 CPU 写入可见，不等同于缓存维护 |
| owned | 连接前授权；调用方另行检查每轮硬件访问权，物理拔线不等于丢失寄存器权限 |
| event | 可空；同步上报控制器采样、请求及故障，禁止阻塞或回调驱动 |

## 操作与错误

先取得板级资源并确认供电、时基、DMA 静默，再绑定并[开始 CDC](USB_QUICKSTART.md)。VDMA 等待 100 ms，EP0 上限 1000 ms；软件状态完成只适用于受限请求，不表示主机确认。停机需确认 START、状态和禁用回读，失败保留内存与时钟。未覆盖冷启动、自由缓存映射、中断模式和设备恢复后的无条件复用。
