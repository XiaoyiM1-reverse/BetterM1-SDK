# FOTG210 VDMA 兼容设备控制器

## 适用条件

单控制器、单 CDC ACM、轮询模式。控制器由一个前台调用方串行驱动；启动前须取得时钟、PHY、IRQ、VDMA 和工作 RAM 的使用权。寄存器偏移相对设备窗口，32 位读写。控制器修订未知，表中位域描述当前驱动采用的约定，不是完整芯片规格。禁止将旧合成模型窗口直接映射至设备。

## 寄存器与位域

| 偏移（十六进制） | 字段及用途 |
|---|---|
| `100` | MAIN：bit2 全局中断使能；bit5 控制器使能；bit6 速度选择读数。轮询时关闭全局中断。 |
| `104` | DAR：bit0–6 地址；bit7 AFTER_CONFIG。配置切换保留低七位。 |
| `114` | PHY：bit0 软件断开，1 为断开。不能据此推断物理拔线。 |
| `120` | CX：bit0 DONE，bit2 STALL，bit3 CLEAR，bit24–30 为候选 OUT 字节数。 |
| `130/134/138/13C` | 组、控制、FIFO、总线中断掩码。屏蔽中断不等于清除事件。 |
| `144` | CX 状态：bit0–5 依次为 SETUP、IN、OUT、END、FAIL、ABORT。 |
| `148` | FIFO 状态：FIFO k 使用 bit `2k` 和 `2k+1` 检查 OUT 就绪或短包，bit `16+k` 检查 IN 条件。 |
| `14C` | 总线状态：bit0–2 复位、挂起、恢复；bit5/6 TX/RX 零长度事件。 |
| `150/154` | RX/TX 零长度状态，端点 n 对应 bit `n-1`。清除语义取决于 IP 修订。 |
| `160/180 + 4*(n-1)` | IN/OUT 端点 MPS：bit0–10 包长，bit11 HALT，bit12 Toggle Reset，IN bit15 发送零长度包。 |
| `1A0` | 端点映射：端点 n 占第 `n-1` 字节，IN 用低半字节，OUT 用高半字节，值为 k。 |
| `1A8/1AC` | FIFO 映射及配置，第 k 字节只改低六位。映射写 n 和方向（IN 置 bit4），配置为 Bulk `22` 或 Interrupt `23`。 |
| `1B0 + 4*k` | FIFO 计数 bit0–10；bit12 清 FIFO。 |
| `300 + 8*c` | VDMA 通道 c：bit0 START，bit1 IN，bit8–24 长度；下一字为总线地址。 |
| `328/32C/330` | VDMA 状态、掩码、使能。状态 bit0–4 为完成，bit16–20 为错误，使能 bit0 控制全局通路。 |

## 端点布局

| USB 地址 | 类型 | FIFO k | 通道 c | MPS 寄存器偏移 | VDMA 参数偏移 |
|---|---|---:|---:|---|---|
| `00/80` | 控制，双向共享 | 专用 | 0 | 固定 64 B | `300` |
| `01` | Bulk OUT | 0 | 1 | `180` | `308` |
| `82` | Bulk IN | 1 | 2 | `164` | `310` |
| `83` | Interrupt IN | 2 | 3 | `168` | `318` |

FIFO3 不分配给类端点，但初始准入和停止检查包含通道 4。数据端点从描述符读取最大包长；驱动仅检查 `1..512` B 容量范围，速度与端点类型的 USB 合规性仍由描述符提供方保证。此映射不同于 SDK 旧模型。

## 操作顺序与故障处理

1. 板级准备完成后保持软件断开，确认各通道空闲，再初始化控制状态与地址。总线复位与板级软件复位不同：先回收在途 DMA，再关闭三个数据端点、重建 EP0、清 DAR 低字节和控制错误状态。
2. `dcd_edpt_open` 在端点与类型校验后写 MPS，以 1→0 脉冲复位 Toggle；依次写端点映射、FIFO 映射和配置。描述符无效或重复打开时返回 `false`，不编程 FIFO。
3. 接受合法配置并准备端点后，在提交 CX_DONE 前更新并复查 DAR。状态提交、事务完成与主机收到数据是不同事件。详情见 [DCD 参考](USB_DCD.md) 和 [CDC 生命周期](CDC_LIFECYCLE.md)。
4. STALL 数据端点置 HALT 并清 FIFO；清除 STALL 时清 HALT 并脉冲 Toggle Reset。EP0 使用 CX_STALL，由新 SETUP 处理重新同步。关闭数据端点仅撤销 FIFO 配置并清 FIFO，不保证映射寄存器复原。关闭全部数据端点同时清 AFTER_CONFIG。
5. 关闭或暂停正拥有 DMA 的端点时进入故障路径，不直接复用缓冲区。控制等待预算 1000 ms，DMA 等待 100 ms；停止等待还受 200000 次轮询上限约束。上述均为驱动策略，不是外设延迟规格；超时不证明通道已停止。保留一块 512 B、32 B 对齐的独占 DMA 中转区，直至静默检查通过。

## 接口与依据

[公共辅助函数](../bsp/usb/board/include/bsp/m1_fotg210.h)只做偏移计算和配置位合成；[内部位域](../bsp/usb/fotg210/src/regs.h)与[端点操作](../bsp/usb/fotg210/src/core.inc)不是应用 ABI。寄存器布局参考 [Faraday FOTG210 VDMA](https://github.com/FaradayA380Platform/Linux/blob/1e9403a4643713b538bccae22c4074b48ae0ed9c/drivers/usb/gadget/udc/fotg210.h)。使用前须独立确认所有状态位清除方式、异常停机和完整冷初始化。
