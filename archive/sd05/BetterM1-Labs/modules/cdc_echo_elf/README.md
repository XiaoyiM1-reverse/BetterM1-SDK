# CDC ACM 回显 ELF · 注入模型

本模块只实现设备端 CDC 枚举与二进制回显。无 MSC、SD 文件访问、原厂 Worker、取景或声音依赖。`cdc_echo_model.elf` 是 ARM926 模型产物，**不是相机固件，也不是现有 YILoader 的 `TEST.ELF`**。

| 项目 | 约定 |
|---|---|
| `echo_model_entry(action, io)` | 0 启动、1 轮询、2 停止；1 表示成功，0 表示失败。调用方提供栈及初始化后的 `.data`/`.bss`，串行调用。 |
| I/O | 启动仅接受模拟、独占后端。I/O 上下文保留至停止成功；轮询失败后先停止，不复用旧状态。 |
| 回显 | DTR 有效的单一会话内，128 B 暂存区保留部分写入的尾部；不加前缀、不输出日志。连接变为不可用时清除应用暂存，不承诺断线或挂起跨状态无损。 |
| ELF | 模型入口 `0x01000000`，与真机地址无关。ARM GCC 15.2.1：text 16,960 B、data 32 B、BSS 1,484 B，不含栈与注入模型。 |

## 复现

从各仓库的共同父目录执行：

```powershell
$s = 'BetterM1-Labs/modules/cdc_echo_elf'
$h = 'BetterM1-Labs/out/cdc-echo-host'
$a = 'BetterM1-Labs/out/cdc-echo-arm'
cmake -S $s -B $h
cmake --build $h --config Release --target test_echo
ctest --test-dir $h -C Release -R cdc_echo_app --output-on-failure
cmake -S $s -B $a -G Ninja "-DCMAKE_TOOLCHAIN_FILE=$PWD/YILoader/cmake/arm-none-eabi.cmake" -DCMAKE_BUILD_TYPE=Release
cmake --build $a --target cdc_echo_model.elf
```

主机测试把同一份回显应用与真实 TinyUSB 类栈链接到注入控制器，验证设备/配置描述符、设置地址和配置、DTR，以及暂停主机读取产生背压后的 1,025 字节逐字节回显。ARM 产物已交叉链接、检查装载段和未解析符号；本测试未运行 ARM 产物或访问相机。

## 实机验收边界

1. **ELF 启动**：现有相机结果只证明私有缓冲区装载。独立执行需要不与加载器重叠的 RX/RW 和栈，以及 ARM926 写后取指同步；模型链接地址不移植到实机。
2. **真实后端**：现有 SDK DCD 使用合成寄存器与模型标识。实机需取得控制器独占，另实现满足时钟、PHY、EP0、真实端点及完成事件要求的后端，并使用项目获分配的 VID/PID。不要并行驱动原厂 MSC，也不要导出 SD。
3. **验收**：PC 识别 CDC ACM，抓包确认描述符与配置完成，再对明确选定的端口运行 [PC 回显检查](../../tools/usb_log/README.md#cdc-回显验收主动收发)。拔线结束当次运行；不要求驻留或热重连。先验证回显，再接入日志。
