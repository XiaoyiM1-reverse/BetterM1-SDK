# 离线 USB CDC ACM 设备

本页仅描述 `LEGACY_MODEL`。选用 `FOTG210` 时请改读[设备后端](physical/README.md)。

`BETTERM1_TINYUSB=ON` 启用 [TinyUSB 0.21.0](../../third_party/tinyusb/README.md) 的设备核心、FIFO、CDC ACM 和无操作系统适配。`BetterM1::TinyUSB` 是上游栈；应用链接 `BetterM1::CDC`，通过 [m1_cdc.h](include/m1_cdc.h) 启动带描述符和 DCD 的完整设备。`BetterM1::USB` 只接受独占的模拟 I/O；主机测试使用 `BetterM1::USBModel` 注入令牌。没有 MSC、存储交接、USB 主机栈或真实 MMIO 后端。

设备仅支持全速，EP0 包长 64，通知 IN `0x81` 包长 8，数据 OUT `0x02` 和 IN `0x82` 包长 64。`ffff:0001` 是模型标识，不用于实机。控制请求由 TinyUSB 解析；BSP 在 SET_ADDRESS 的 IN 零长度包完成后才写入地址。

## 调用约定

1. 单一执行上下文调用 `m1_cdc_start(&io, timeout_ms)`，超时是单个包的模型时间，范围 `1..INT32_MAX` 毫秒。I/O 上下文必须保持有效，直到停止成功。
2. 每次主机令牌或时间推进后调用 `m1_cdc_poll()`，先服务控制器，再处理最多 16 个栈事件。也可以先调用 `tusb_int_handler(0, true)` 模拟一次中断，再轮询。禁止并发、嵌套和长时间只入队不轮询。
3. `m1_cdc_connected()` 要求已配置、未挂起且 DTR 置位。读写返回实际读取或入队的字节数，每次最多 128 字节，调用方保留未提交的尾部。写入成功不代表主机已取走数据。主机拔出后先处理拔出事件，再调用 `tud_connect()`，由主机复位、重新枚举和设置 DTR。
4. 空闲 OUT 超时会重新挂接。其他传输故障使轮询返回 `false`，避免 CDC 将失败的传输当作成功处理。此时调用 `m1_cdc_stop()`；若停止失败，保留 I/O 和缓冲区，待模拟控制器允许停止后重试，成功前不得重新启动。

## 验证与边界

在 SDK 根目录执行：

```sh
cmake -S . -B build/usb -DBETTERM1_TINYUSB=ON -DBUILD_TESTING=ON
cmake --build build/usb --config Release --target test_tinyusb_cdc
ctest --test-dir build/usb -C Release -R tinyusb_cdc --output-on-failure
```

[主机测试](test_tinyusb_cdc.c) 通过模型读写端点，覆盖分包描述符、STALL 恢复、配置与取消配置、线路编码、DTR/RTS、双向传输、背压、零长度包、挂起恢复、断开重连、超时和停止重试。MSVC 通过 [构建规则](msvc.cmake) 在构建树补齐编译器属性并省略三个已由 DCD 实现的弱函数默认值；其余默认回调在 MSVC 下是普通函数。GCC 直接编译上游源码。

ARM926EJ-S、GCC 15.2.1、Release `-Os` 下，以 `arm-none-eabi-size -t` 汇总 CDC、TinyUSB 和 USB 三个静态库的对象：text 16,484 B、data 32 B、bss 1,346 B。未计链接裁剪、对齐、调用栈和运行库，需提供 `memcpy`、`memset`。模型验证不覆盖 PHY、电源、真实中断时序、缓存一致性或操作系统串口驱动兼容性。
