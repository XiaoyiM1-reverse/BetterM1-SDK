# USBLog — Log 环到 CDC IN 的单向适配器

| 参数 | 规格 |
|---|---|
| CMake | `BETTERM1_LOG=ON` 且 `BETTERM1_TINYUSB=ON`；链接 `BetterM1::USBLog` |
| C11 接口 | `<betterm1/usb_log.h>`：`size_t betterm1_usb_log_drain(size_t budget)` |
| 输入 | 现有全局 Log 环；可用 `BETTERM1_LOG_CAPACITY - 1` 字节，默认 255 |
| 输出 | CDC 数据 IN `0x82`，全速模型 MPS 64 字节、TX FIFO 128 字节；原始字节流，无帧、转义或换行转换 |
| 调度 | 主循环串行调用；每次至多一次 CDC 写，不等待主机、不调用 poll、不读 OUT |
| 资源 | 无新增队列、堆、静态状态、定时器或中断；功耗、时延及实际吞吐量未实测 |

## 调用约定

在启动时执行一次 `betterm1_log_init(NULL, NULL)`，由应用持有 CDC 的启动、轮询和停止。初始化 Log 会清空待发数据和丢弃计数，重连时不要重复初始化。示例在 `m1_cdc_start()` 成功后运行：

```c
#include "betterm1/log.h"
#include "betterm1/usb_log.h"
#include "m1_cdc.h"

bool log_service_step(void)
{
    if (!m1_cdc_poll()) return false;
    (void)betterm1_usb_log_drain(64);
    return true;
}
```

用 `betterm1_log_write(data, size)` 入队。所有访问串行化；不要同时用其他消费者排空同一环。`poll` 失败时由应用处理传输故障，成功 `m1_cdc_stop()` 后再启动。无日志时仍需正常轮询。

## 状态与计数

| 条件 | 结果 |
|---|---|
| 空环、零预算、未配置、未置 DTR、挂起、断开、TX 满 | 返回 0，环尾不动；下轮再试 |
| CDC 接受前缀 | 仅推进返回的字节数，至多为预算和首个连续区段长度中的较小值；跨环尾需再次调用 |
| Log 空间不足 | 整次写入失败，`betterm1_log_dropped()` 加 1，按写入次数计，模 2³²；重试排空不计丢弃 |
| 传输中断线 | 尚在环内的字节可在重连后继续发送；已交给 CDC 的字节可能丢失，不重放、不计入 Log 丢弃数 |

返回值代表协议栈已接受的字节数，并非主机收讫。模型测试 `usb_log_model` 不涉及物理控制器初始化、上传协议或硬件枚举结论。
