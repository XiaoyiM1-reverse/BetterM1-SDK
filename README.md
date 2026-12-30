# BetterM1 SDK · 开发预览

**[SD05 开发归档与复工指南](archive/sd05/README.md)** · 2026-12-31。包含配套工程源码、文档、实机结论与未完成项；归档不参与 SDK 默认构建。

[CDC Echo 接入](docs/USB_QUICKSTART.md) · [可注入 HAL](docs/M1_USB_HAL.md) · [事件记录](docs/TRACE_API.md)。下述实机数据来自迁移前实现，新后端须独立复验。

**USB 开发入口**：[FOTG210 VDMA 板级约定](docs/USB_DCD.md) · [CDC 请求与串口生命周期](docs/CDC_LIFECYCLE.md) · [实机实验及配对工具](https://github.com/XiaoyiM1-reverse/BetterM1-Labs/tree/main/modules/usb_hosted)。`BETTERM1_USB=ON` 导出 `BetterM1::USBBoard`；公共头不执行硬件访问。实机回显已有两轮正向证据，活动后退出与电源管理仍待验证。

面向小蚁 M1 的 C11 板级支持库，提供外设接口、[块设备抽象](bsp/sd/include/bsp/blockdev.h)和 [FatFs R0.16 适配](middleware/fatfs/README.md)。库本身不含完整冷启动流程。集成方负责确认设备所有权、时钟和供电状态，写入功能需单独评估。

`BetterM1::Storage` 链接 BSP；启用 `BETTERM1_FATFS=ON` 提供 `BetterM1::FatFs`，只读配置另设 `BETTERM1_FATFS_READONLY=ON`。

[四仓职责与依赖决策](docs/REPOSITORIES.md) · [产品固件](https://github.com/XiaoyiM1-reverse/BetterM1-Firmware) · [开发加载器](https://github.com/XiaoyiM1-reverse/YILoader)。消费者通过 CMake `BetterM1::BSP` 链接。主机有 C11 编译器和 Ninja 时（Windows 使用 VS 开发者终端）：

```sh
cmake --preset host-debug
cmake --build --preset host-debug
ctest --preset host-debug
```

`BETTERM1_ELF` 与 `BETTERM1_LOG` 分别导出 [BetterM1::ELF](middleware/elf/README.md) 和 [BetterM1::Log](services/log/README.md)，独立构建默认开启。主机可额外启用 `BETTERM1_LOG_HOST_EASYLOGGER`。另见 [USB DCD 选型](docs/USB_DCD.md)。

参考手册：[CPU](docs/M1_CPU.md) · [MMIO](docs/M1_MMIO.md) · [Timer](docs/M1_TIMER.md) · [DMA](docs/M1_DMA.md) · [SD](docs/M1_SD.md)。[RAM 入口示例](examples/hello_world/README.md) 单独交叉链接，不参与默认主机构建。

板级参考：[GPIO 与引脚复用](docs/M1_GPIO_PINMUX.md) · [电源管理](docs/M1_POWER.md) · [时钟与复位](docs/M1_CLOCK_RESET.md) · [看门狗与复位诊断](docs/M1_WATCHDOG.md)。参考手册中未确认的字段不构成寄存器写入规范。

[SDK 目录与发展规划](docs/SDK_STRUCTURE.md) 说明现有模块、未来目录布局和新增代码的归属。

**参与开发：** 从[贡献指南](CONTRIBUTING.md)开始。SDK 可单独构建和测试，不需要相机、原厂镜像或 YILoader。

[单扇区诊断接口](docs/SD_PROBE.md)：提供有界事件记录和单扇区结果；调用方须先取得控制器独占访问权。

[DMA 外设参考手册](docs/M1_DMA.md) 列出通道窗口及 DMA1 读写语义。[DMA 事件模型测试](tests/test_dma_model.c) 只验证软件通知顺序，不驱动硬件。

## 独立构建与测试

安装 CMake 3.21+ 和 C11 编译器，在仓库根目录执行：

```sh
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build --config Release
ctest --test-dir build -C Release --output-on-failure
```

[控制器模型测试](tests/test_sdhost_model.c) 和 [轮询及故障测试](tests/test_sd_poll.c) 使用内存数据，不访问物理设备。主机库仅用于开发；目标程序需用目标工具链重新编译，交叉编译时可传 `-DBUILD_TESTING=OFF`。

## 接入 CMake 工程

```cmake
add_subdirectory(BetterM1-SDK)
target_link_libraries(my_app PRIVATE BetterM1::BSP)
```

SD 源码、公共头和测试模型分别位于 `bsp/sd/src/`、`bsp/sd/include/bsp/` 和 `bsp/sd/model/`。应用仍使用 `#include <bsp/m1_sd.h>` 和 `#include <bsp/sd_poll.h>`；链接 `BetterM1::BSP` 时会自动加入公共头目录。启动层承担供电、引脚、时钟及独占访问交接。先读[接口约定](docs/M1_SD_CONFIG.md)，再看[外设参考](docs/M1_SD.md)和[BSP 目录](bsp/README.md)。测试模型不链接进库。
