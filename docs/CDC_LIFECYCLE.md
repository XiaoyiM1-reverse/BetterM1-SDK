# CDC ACM 串口生命周期

FOTG210 配置使用[独立启动与停止接口](../middleware/tinyusb/physical/README.md)，接入见[示例](USB_QUICKSTART.md)。

**适用范围：** [SDK 全速单实例模型](../middleware/tinyusb/README.md)，TinyUSB 0.21.0，控制接口 0、数据接口 1。以下端点、容量与超时策略属于该配置，不代表 M1 实机寄存器行为或主机串口驱动的固定开关顺序。

## 控制传输

**请求分类接口**：[m1_cdc_status_classify](../bsp/usb/board/include/bsp/m1_cdc_status.h) 通过 `BetterM1::USBBoard` 公开。输入为有效的 8 B SETUP、控制接口号及已收数据字节数。仅接受下表两类 OUT，控制线只允许低两位，线路编码要求 wValue=0。其他请求、空指针或长度不符返回 `M1_CDC_STRICT`。函数无 MMIO、无分配，不验证编码内容，不授予硬件访问权限，也不直接触发 ACK。

下表为正常请求，`wIndex = 0`。IN、OUT 均以主机为参照。EP0 最大包长为 64 B，ZLP 为零长度包。

| 请求 | `bmRequestType / bRequest` | 数据阶段 | 状态阶段 | 类驱动行为 |
|---|---|---|---|---|
| `SET_LINE_CODING` | `0x21 / 0x20` | OUT 7 B | IN ZLP | 数据阶段写入编码结构，ACK 后调用 `tud_cdc_line_coding_cb` |
| `GET_LINE_CODING` | `0xA1 / 0x21` | IN 7 B | OUT ZLP | 返回当前编码，不改变控制线 |
| `SET_CONTROL_LINE_STATE` | `0x21 / 0x22` | 无，`wLength = 0` | IN ZLP | ACK 后保存 `wValue` 低字节，再调用 `tud_cdc_line_state_cb` |

**控制写完成条件。** SETUP 解析、OUT 数据接收、提交状态 IN 和状态 IN 完成是不同事件。无数据控制写从 SETUP 直接提交状态 IN。DCD 应在状态事务成功结束后，对 `0x80` 上报一次长度为 0 的完成事件。设备任务处理该事件时，先调用 `dcd_edpt0_status_complete`，再向已注册的处理函数分派 `CONTROL_STAGE_ACK`。这里的 ACK 是软件阶段，不是 SETUP 包的总线握手，也不是 bulk 数据已交付的凭据。

[设备核心](../third_party/tinyusb/src/device/usbd.c)的 `usbd_control_xfer_cb` 按端点方向识别状态阶段，检查实际长度为零，但忽略 `result`。因此 [DCD 适配层](../middleware/tinyusb/m1_cdc.c)须拦截失败的 EP0 完成；新 SETUP 取代旧请求时须撤销旧传输，避免迟到的同向完成作用于新请求。若后端自动处理状态包，仍须按完成语义通知栈，避免重复发包或遗漏完成。

## 连接判定与重开

`m1_cdc_connected()` 要求无故障、栈已初始化、设备已配置且未挂起，并且 DTR 为 1。下表假定其余条件均满足，取值以设备任务处理完状态阶段为准。

| `wValue[1:0]` | RTS（位 1） | DTR（位 0） | SDK 读写 |
|---|---|---|---|
| `00` | 0 | 0 | 返回 0 |
| `01` | 0 | 1 | 允许 |
| `10` | 1 | 0 | 返回 0 |
| `11` | 1 | 1 | 允许 |

RTS 不承担本配置的发送流控。波特率等线路编码也不控制 USB 传输速率。主机打开或关闭串口句柄时，设备只观察实际收到的请求；重复设置同一值仍可触发回调，回调次数不等于打开次数。

| 事件 | 状态与缓冲区 | 调用方动作 |
|---|---|---|
| 同一配置下 DTR 清零再置位 | 关闭期间 SDK 停止接受读写；[CDC 类驱动](../third_party/tinyusb/src/class/cdc/cdc_device.c)不因此清 FIFO 或取消在途传输，OUT 仍可能接收数据 | 持续轮询，DTR 恢复后再读写。若要求会话隔离，在应用协议中区分会话，勿假定首字节属于新会话 |
| 挂起、恢复 | 挂起期间 `tud_ready()` 为假；恢复本身不构成新的控制线请求 | 恢复后重新检查连接条件 |
| 总线复位、取消配置后重新配置 | 类复位清控制线并关闭流；重新打开数据端点时，默认非持久化的 RX、TX FIFO 被清空，重新投递 OUT | 等待有效配置和 DTR；物理拔出对应的模型事件须先处理，再执行 `tud_connect()` 并重新枚举 |

## 背压与空闲处理

[缓冲区配置](../middleware/tinyusb/include/tusb_config.h)：RX、TX FIFO 各 128 B，单次 SDK 读或写最多 128 B。`0x81` 为通知 IN（8 B），不承载串口字节流。

| 方向 | [端点流](../third_party/tinyusb/src/tusb.c)行为 | 应用约束 |
|---|---|---|
| OUT `0x02`，MPS 64 B | 配置时预投递接收。RX 剩余空间小于 64 B 时停止投递；读取释放至少一个包的可用空间后可再次投递 | 及时消费 RX；读到 0 不代表断开。仅靠轮询不会释放已占用的 FIFO 空间 |
| IN `0x82`，MPS 64 B | TX 禁止覆盖，即使 DTR 为 0。写入后尝试 flush，IN 完成后继续发送；队列耗尽且末次非零长度为整包倍数时可补发 ZLP | 按返回值推进发送位置，保留未接收的尾部。返回 0 时让出执行权。入队、flush 和 ZLP 均不表示主机应用已读取 |

主循环串行调用 `m1_cdc_poll()`，即使未连接或暂时无数据也要服务控制器和设备任务。每次最多处理 16 个栈事件。禁止在等待 DTR 或 TX 空间的循环中停止轮询。

**模型超时分支：** 仅 `M1_USB_TIMEOUT`、端点 `0x02`、`actual = 0` 三项同时满足时，将空接收完成交给栈，以释放忙状态并在空间足够时重新投递。不得将此例外推广到 EP0、IN 或部分接收。其他传输失败使适配层进入故障状态；`m1_cdc_poll()` 返回 `false` 时停止收发并调用 `m1_cdc_stop()`。停止失败须保留 I/O 上下文和缓冲区，待停止成功后方可重新启动。
