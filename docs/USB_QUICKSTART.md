# USB CDC 应用接入

适用于已绑定 M1 FOTG210 控制器的前台应用。先核对[控制器约束](USB_DCD.md)及 [CDC 后端](../middleware/tinyusb/physical/README.md)。本页不提供冷启动、外设归属转移或调度器实现。合成模型使用不同的启动接口与端点布局。

## 操作顺序

1. 板级调用方取得独占资源，确认时基、时钟、PHY、DMA 映射和缓存策略，绑定控制器。明确分配 VID/PID，选择唯一的设备后端。应用层不访问这些寄存器。
2. 链接 [Echo 示例](../examples/usb_echo/README.md) 和公共 CDC 接口。一次调用只做有限工作，按平台调度预算重复执行。
3. 收到停止请求或轮询失败时，仍有硬件访问权才能执行停止。若访问权丢失，保留现场，不继续访问。成功静默后才进行板级释放。

```c
#include "m1_cdc.h"
#include "usb_echo.h"

static void observe(uint8_t event)
{
    if (event == M1_CDC_RESET || event == M1_CDC_DOWN ||
        event == M1_CDC_EVENT_LINES || event == (M1_CDC_EVENT_LINES | M1_CDC_RTS))
        usb_echo_reset();
}

bool echo_begin(void)
{
    usb_echo_reset();
    return m1_cdc_begin(observe);
}

bool echo_poll(void)
{
    if (!m1_cdc_poll()) return false;
    usb_echo_step(0, 0);
    return true;
}

bool echo_stop(void) { return m1_cdc_stop(); }
```

## 验收条件

主机先关闭本地回显，打开串口并设置 DTR，再核对随机二进制数据。建议从 1025 B 跨包测试开始，递减覆盖最大包长及其前后一个字节，最后关闭重开再测。发送入队、VDMA 结束、应用收到数据与最终停止成功分别记录；退出与恢复需独立验收。串口和 USB 日志不得同时消费同一字节流。
