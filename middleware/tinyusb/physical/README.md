# CDC ACM · FOTG210 轮询后端

单控制器、单 CDC 实例、无 RTOS。该配置与[合成控制器后端](../README.md)互斥。`include/tusb_config.h` 必须对所有 TinyUSB 翻译单元一致，链接时仅提供一份 DCD 和一份描述符；构建 `descriptors.c` 时显式提供 `CDC_PHYSICAL_VID` 和 `CDC_PHYSICAL_PID`。设备字符串保持现有枚举兼容性，未提供序列号。不得用实验标识发行产品。

| 资源 | 值 |
|---|---|
| 控制接口 / 数据接口 | 0 / 1 |
| EP0 | 64 B |
| 数据 OUT / IN | 01 / 82；全速 64 B，高速 512 B |
| 通知 IN | 83，16 B |
| CDC RX / TX FIFO | 各 1024 B，禁用未连接时覆盖 |
| 事件队列 / 单轮事件上限 | 16 / 16 |

高速是控制器可选协商能力，不代表实板高速通过。与[CDC 生命周期](../../../docs/CDC_LIFECYCLE.md)中的模型共享读写语义，但端点、容量、启动和关闭策略有区别。此后端在 DTR 清零时丢弃软件队列，不取消在途数据。

## API Reference

全部调用由单一前台串行执行。公共头：[m1_cdc.h](include/m1_cdc.h)。

| 方法 | 约定 |
|---|---|
| `m1_cdc_begin(event)` | 外部绑定 DCD 后启动协议栈。观察者可空。在本次独占生命周期内只调用一次；启动失败也要进入停止检查。 |
| `m1_cdc_poll()` | 先处理控制器，再运行无等待的设备任务。失败锁存至停止，禁止继续读写。 |
| `m1_cdc_mounted()` / `m1_cdc_connected()` | 前者检查配置状态，后者另需未挂起且 DTR 有效。 |
| `m1_cdc_read()` / `m1_cdc_write()` | 各单次最多 1024 B，未连接或无进展返回 0。写入后尝试 flush，返回的是接受量。 |
| `m1_cdc_flush()` | 对未提交的 IN 数据再尝试一次，不等候主机读取。 |
| `m1_cdc_stop()` | 在仍拥有寄存器访问权时先静默 DCD，再释放 TinyUSB。失败时保留时钟、控制器和 RAM，不视为可以重新启动。 |

观察者同步接收 `M1_CDC_RESET`、`M1_CDC_SETUP`、`M1_CDC_DOWN` 或 `M1_CDC_EVENT_LINES | DTR | RTS`。低两位依次为 DTR、RTS。重复 DOWN 通知是允许的。回调只记状态或清应用游标，不阻塞、不重入栈。设备任务须持续轮询，计时、资源所有权检查、停止后板级释放和异常处理由外层负责。
