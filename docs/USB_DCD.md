# M1 USB 设备控制器与 DCD 移植要求

**适用范围：单实例设备端 CDC ACM。** 默认使用[合成模型](../middleware/tinyusb/README.md)。[FOTG210 路径](M1_USB_HAL.md)可显式绑定板级后端；下文候选布局不代替[已实现的寄存器约定](M1_FOTG210.md)。USB 独占与 SD 卷归属分别判断。

DCD 负责端点、传输、设备状态和中断事件。USB 设备栈负责控制请求与类协议；应用负责数据消费和存储访问策略。

## 1. 控制器与寄存器参考

### M1 托管适配与验证范围

[板级公共头](../bsp/usb/board/include/bsp/m1_fotg210.h)只描述相对偏移与纯计算。`m1_fotg_vdma_offset(channel)` 对 0 返回控制通道，对 1–4 返回 FIFO0–3 的参数偏移，非法值返回 `UINT32_MAX`，调用方必须在访存前排除。端点号须先按实际 FIFO 映射转换。`m1_fotg_dar_config(dar, enabled)` 只改变 bit7，非零表示启用，调用方负责读回与时序。

| 项目 | 托管实机观察或约束 |
|---|---|
| 配置 | 端点就绪后、CX_DONE 前更新 DAR。一次空闲运行低字节 04 → 84，约 120 秒后正常返回。DAR、TinyUSB mounted 和状态 ACK 分别判断。 |
| EP0 | [控制写分类](CDC_LIFECYCLE.md)不等于完成。先处理复位、错误、SETUP 替换及在途 DMA。软件完成不是总线 ACK 证据。 |
| 端点 | 实验描述符 OUT 01、IN 82、通知 83；与 SDK 注入模型编号不同。全速 Bulk MPS 64 B，应用长度 512 B 不代表高速协商。 |
| 数据 | 两轮各 17 项随机回显，单轮每方向 6978 B，覆盖 1–1025 B 中的边界样本及关闭重开。PC 与总线数据一致；未验证持续吞吐、任意拔插或独立冷启动。 |
| 退出 | 两轮有数据的实验均缺卡端报告，其中一次端口约 78.7 秒后移除。未确定黑屏原因。主机回显通过不表示 DMA 释放、时钟恢复或报告保存通过。 |

以下为 IP 参考而非板级访问许可；具体修订、ZLP 清除方式及持续背压行为仍需独立核验。

优先评估兼容 Faraday FOTG210 的 VDMA 变体。下表按 [Faraday FOTG210 寄存器定义](https://github.com/FaradayA380Platform/Linux/blob/1e9403a4643713b538bccae22c4074b48ae0ed9c/drivers/usb/gadget/udc/fotg210.h)列出候选布局。**偏移相对控制器窗口，仅供核对，不构成 M1 的寄存器访问规范。** M1 的窗口基址、访问宽度、复位值、IP 修订和状态清除方式均待确认。

`ep` 表示非零端点号，`k` 表示映射后的 FIFO 索引。端点地址含方向位，不可直接作为 FIFO 索引。

| 寄存器 | 相对偏移 | 参考字段 |
|---|---|---|
| `DISGR1` | `0x148` | 位 `2*k`、`2*k+1` 分别对应 FIFO OUT 和短包事件 |
| `INEPMPSR` / `OUTEPMPSR` | `0x160 + 4*(ep-1)` / `0x180 + 4*(ep-1)` | `[10:0]`：最大包长（MPS） |
| `FIBCR` | `0x1B0 + 4*k` | `[10:0]`：FIFO 字节计数 |
| `CXFPS1` / `CXFPS2` | `0x300` / `0x304` | 控制 FIFO 的 VDMA 参数与缓冲地址 |
| `FNPS1` / `FNPS2` | `0x308 + 8*k` / `0x30C + 8*k` | 数据 FIFO 的 VDMA 参数与缓冲地址 |
| `DISGR3` | `0x328` | 位 0：控制 FIFO 完成；位 1–4：FIFO 0–3 完成。错误位及清除时序需单独确认 |

参考布局中 `CXFPS1` 和 `FNPS1` 的 `[24:8]` 为长度，位 1 为方向，位 0 为 START。字段宽度不等于 M1 的单次传输上限。START 自清、DMA 地址对齐、可达范围、端点和 FIFO 数量、扩展窗口、中断源号（候选 `0x34`）及路由均待确认。EP0 的 64 B 最大包长不足以判断协商速度。

### 编程模型差异

- SDK 模型包含合成寄存器和事件位，地址与位定义仅在注入后端内有效。例如模型 `DISGR3` 错误位为 8–12，Faraday 参考布局为 16–20。这些差异需要板级适配和实测核对，不能通过替换基址消除。
- [Linux v6.12 FOTG210 头文件](https://github.com/torvalds/linux/blob/adc218676eef25575469234709c2d87185ca223a/drivers/usb/fotg210/fotg210-udc.h)及[实现](https://github.com/torvalds/linux/blob/adc218676eef25575469234709c2d87185ca223a/drivers/usb/fotg210/fotg210-udc.c)使用 `0x1C0`、`0x1C8`、`0x1CC` 的单 DMA 接口，与按 FIFO 配置的 VDMA 接口不同。Faraday 参考头（GPL-2.0+）和 Linux 实现（GPL-2.0）仅作公开参考。
- [DWC2](https://github.com/hathach/tinyusb/blob/dae3f9a366bfcddbf9dcf1b48d7500286a849539/src/portable/synopsys/dwc2/dwc2_type.h)使用 `DCFG` 和独立 IN/OUT 端点寄存器；[MUSB](https://github.com/hathach/tinyusb/blob/dae3f9a366bfcddbf9dcf1b48d7500286a849539/src/portable/mentor/musb/musb_type.h)使用 `INDEX` 与端点 CSR；[ChipIdea HS](https://github.com/hathach/tinyusb/blob/dae3f9a366bfcddbf9dcf1b48d7500286a849539/src/portable/chipidea/ci_hs/dcd_ci_hs.c)使用 `ENDPTLISTADDR`、`ENDPTPRIME` 和 dQH/dTD。这些 DCD 与候选布局不兼容，仅替换基址不足以完成移植。

## 2. 设备栈候选与接口

优先评估 TinyUSB，其事件接口显式区分中断和非中断上下文。CherryUSB 作为备选。两者应使用相同描述符、队列深度和负载比较代码体积、工作 RAM、吞吐及恢复行为，最终配置只链接一个设备栈。

| 候选版本 | 公开源码与许可 | M1 适配要求 |
|---|---|---|
| [TinyUSB 0.21.0](https://github.com/hathach/tinyusb/releases/tag/0.21.0) | [MIT](https://github.com/hathach/tinyusb/blob/dae3f9a366bfcddbf9dcf1b48d7500286a849539/LICENSE)；[DCD 接口](https://github.com/hathach/tinyusb/blob/dae3f9a366bfcddbf9dcf1b48d7500286a849539/src/device/dcd.h) | 该版 [portable 目录](https://github.com/hathach/tinyusb/tree/dae3f9a366bfcddbf9dcf1b48d7500286a849539/src/portable)未包含 FOTG210 DCD，需实现设备后端。 |
| [CherryUSB v1.7.0](https://github.com/cherry-embedded/CherryUSB/releases/tag/v1.7.0) | [Apache-2.0](https://github.com/cherry-embedded/CherryUSB/blob/b8558218b2b6477665c8c618917f16d0ad9d7dda/LICENSE)；[DCD 接口](https://github.com/cherry-embedded/CherryUSB/blob/b8558218b2b6477665c8c618917f16d0ad9d7dda/common/usb_dc.h) | [支持列表](https://github.com/cherry-embedded/CherryUSB/blob/b8558218b2b6477665c8c618917f16d0ad9d7dda/README.md#usb-ip-support)列出 FOTG210 VDMA，但该版 [port 目录](https://github.com/cherry-embedded/CherryUSB/tree/b8558218b2b6477665c8c618917f16d0ad9d7dda/port)未包含对应实现，[专页](https://github.com/cherry-embedded/CherryUSB/blob/b8558218b2b6477665c8c618917f16d0ad9d7dda/docs/zh/usbip/fotg210.rst)仅有标题。需单独核对后端来源、许可及板级依赖。 |

集成时锁定提交与归档校验值，按实际编译、分发的文件保留版权、许可、适用的 NOTICE 和修改记录。子组件可能另有许可，例如 [CherryUSB ChipIdea DCD](https://github.com/cherry-embedded/CherryUSB/blob/b8558218b2b6477665c8c618917f16d0ad9d7dda/port/chipidea/usb_dc_chipidea.c#L1-L12)含 BSD-3-Clause 与 Apache-2.0 声明。

| 功能 | TinyUSB 0.21.0 | CherryUSB v1.7.0 |
|---|---|---|
| 初始化与 IRQ | `dcd_init(rhport, rh_init)`、`dcd_deinit`、`dcd_int_handler`、中断使能与连接控制 | `usbd_initialize(busid, reg_base, event_handler)`、`USBD_IRQHandler(busid)`；通过 `usbd_register_dc_driver` 注册驱动或按[模板](https://github.com/cherry-embedded/CherryUSB/blob/b8558218b2b6477665c8c618917f16d0ad9d7dda/port/template/usb_dc.c)链接后端 |
| 端点传输 | `dcd_edpt_xfer` 接收 `uint16_t` 长度与 `is_isr`；用 `dcd_event_xfer_complete` 报告实际长度和结果 | `usbd_ep_start_read/write` 使用 `uint32_t` 长度；通过 `usbd_event_ep_in/out_complete_handler` 报告实际长度，错误或撤销不得作为成功上报 |
| EP0 | `dcd_set_address` 路径负责状态 IN；通过 `dcd_event_bus_reset` 和 `dcd_event_setup_received` 上报事件 | `usbd_set_address` 与[设备核心](https://github.com/cherry-embedded/CherryUSB/blob/b8558218b2b6477665c8c618917f16d0ad9d7dda/core/usbd_core.c)协调地址生效时序，避免重复发送状态包；`usbd_get_port_speed` 返回协商速度 |
| 裸机调度 | `CFG_TUSB_OS=OPT_OS_NONE`，按 [OSAL NONE](https://github.com/hathach/tinyusb/blob/dae3f9a366bfcddbf9dcf1b48d7500286a849539/src/osal/osal_none.h)提供 `tusb_time_millis_api()`，主循环调用 `tud_task()` | 关闭 `CONFIG_USBDEV_EP0_THREAD`；EP0 回调可能在 IRQ 上下文执行，应用工作转交主循环 |

## 3. 平台约束

- **所有权。** 按[目录规范](SDK_STRUCTURE.md)分离 BSP、栈适配与应用。独立运行需明确时钟、复位、PHY、VBUS、上拉、软断开、引脚、电源和专用 RAM。链加载不自动转移资源。共存模式须由宿主阻止重入、排空或取消队列、停止 DMA、解绑 IRQ，并约定复位与恢复流程；条件不全时保持禁用。
- **中断与超时。** 遵循 [MMIO](M1_MMIO.md) 与 [CPU/IRQ](M1_CPU.md) 约定。区分设备状态清除和中断控制器应答，确认读副作用及 W1C/W0C 属性后再访问。ISR 仅处理必要状态和通知。等待使用独立时基、明确截止时间与失败分支。
- **端点。** 单 CDC ACM 需要双向控制 EP0、bulk IN、bulk OUT 和 interrupt IN。确认端点类型、方向与 FIFO 映射后限定队列深度和在途数。支持 NAK、STALL、清除 STALL 后的数据切换位复位，以及总线复位和断开清理。仅在明确 FIFO 与 SETUP 数据接口后启用 PIO。默认关闭 ISO 和远程唤醒。
- **DMA。** 分别确认 CPU 虚拟地址、缓存属性和设备总线地址。缓冲区须独占缓存行或使用对齐的中转缓冲。IN 传输由设备读 RAM，提交前 clean 并按平台要求排空写缓冲；OUT 传输由设备写 RAM，交接前处理脏行，完成后 invalidate 再读取。`volatile` 和写缓冲排空均不能替代缓存维护。取消或超时后，确认 DMA 停止再回收缓冲。USB DMA 与 [SD DMA1](M1_DMA.md) 相互独立。

## 4. 验收条件

### 托管轮询的交接要求

文件任务能回调、软件 tick 推进和设备模式为零分别是调度、计时和模式观察，不是控制器所有权。模式启动操作可能同时注册原厂 ISR、改变时钟和设备使能；模式停止返回不代表端点与 DMA 已停止。必须分别确认没有新提交、原 ISR 已退出且路由隔离、在途传输已结算、控制器与缓冲区已交接、能够安全归还。任意条件未知时只执行调度诊断。轮询服务在独立任务中运行，回调不等待自身队列；停机失败时禁止复用缓冲。

| 范围 | 验收要求 |
|---|---|
| 硬件接口 | 明确访问窗口、位宽、状态清除、IRQ 路由、PHY 时序、DMA 地址、缓存范围和取消语义。关键项未知时仅运行模型和交叉链接。 |
| 主机模型 | 覆盖 SETUP 抢占、地址与配置请求、短包、整包、零长度包、STALL 恢复、复位、取消、重复或过期 IRQ、错误和超时。越界请求不得写寄存器；检查缓存维护、启动顺序及缓冲生存期。 |
| ARM 交叉链接 | 同配置比较无 USB 与单 CDC 构建，检查未解析符号、HAL/OS 依赖和 ARMv5 指令兼容性。按[资源预算](SDK_ROADMAP.md#4-镜像存储与运行内存)核算镜像增量（目标 ≤ 24 KiB）和工作 RAM（目标 ≤ 8 KiB）。 |
| 枚举 | 在资源独占、可恢复且断开连接的条件下确认时钟、PHY、复位与 IRQ，再启用 EP0。通过 usbmon 或 USBPcap 核对总线复位、8 B SETUP、描述符、SET_ADDRESS 状态阶段、SET_CONFIGURATION 和非法请求 STALL。重复连接不得触发复位风暴或存储写入。 |
| CDC ACM | 使用分配给目标设备的 VID/PID。验证类请求、双向数据、跨包、背压、在途拔插、挂起与恢复、异常取消和重连。记录吞吐、延迟、IRQ 峰值、超时、栈及 RAM 高水位。不得出现重复完成、数据损坏、越界访问或缓冲提前复用。 |

MSC 需单独验收。移交卷之前，分别确认应用停止访问、USB 队列排空、USB DMA 停止、SD 请求完成、卡写回和卷卸载；接收方取得所有权后再挂载。禁止 USB 与本地文件系统同时写同一卷。HID、PTP/MTP、DFU、UVC 和音频不属于 CDC 验收范围。

## 5. 托管轮询会话接口

[m1_usb_session.h](../bsp/usb/board/include/bsp/m1_usb_session.h) · `BetterM1::USBBoard` · 调用环境：单任务、非 ISR。`m1_usb_session_next` 无静态状态，无分配，无 MMIO。调用方分别按无符号 32 位差传入调度 tick 和独立计时毫秒；两者不得互换，采样间隔必须短于各自回绕周期。

| 优先级 | 条件 | 返回值 | 调用方动作 |
|---:|---|---|---|
| 1 | 访问前提丢失 | `M1_USB_ISOLATE` | 停止访问，保留缓冲和代码，禁止重入 |
| 2 | 预算耗尽或任一上限为零 | `M1_USB_EXHAUSTED` | 记录错误，尝试受限停止 |
| 3 | 断开或任一时间达限 | `M1_USB_END` | 停止提交，确认在途完成 |
| 4 | 其余 | `M1_USB_SERVICE` | 轮询一次，扣减预算，定期让出处理器 |

阶段值 1–9：等待、接入、板级准备、协议栈初始化、服务、停止、释放、已释放、隔离。隔离原因 1/2/3 分别为访问丢失、控制器停止失败、板级释放失败。判定仅约束下一步，不证明所有权、物理断开或主机已收到数据。初始化前需另行检查原有处理者、控制器初态及传输状态。恢复时先确认 VDMA，再释放时钟，最后撤销宿主入口门控。各版本的时钟位、地址、插拔处理和物理 DCD 保留在 Labs；SDK 默认后端仍不发起板级访问。
