# BetterM1 SDK · 开发预览

面向 M1 的 C11 板级支持库。提供 ARM 内核操作、寄存器访问、计数与超时、DMA1 状态读取、SDHC 单扇区轮询读写及交接检查。RW5 共存路径实测通过，独立冷初始化仍待验证；本库不是可刷写固件。

[三仓职责与依赖决策](docs/REPOSITORIES.md) · [产品固件](https://github.com/XiaoyiM1-reverse/BetterM1-Firmware) · [开发加载器](https://github.com/XiaoyiM1-reverse/YILoader)。消费者通过 CMake `BetterM1::BSP` 链接。主机有 C11 编译器和 Ninja 时（Windows 使用 VS 开发者终端）：

```sh
cmake --preset host-debug
cmake --build --preset host-debug
ctest --preset host-debug
```

参考手册：[CPU](docs/M1_CPU.md) · [MMIO](docs/M1_MMIO.md) · [Timer](docs/M1_TIMER.md) · [DMA](docs/M1_DMA.md) · [SD](docs/M1_SD.md)。[RAM 入口示例](examples/hello_world/README.md) 单独交叉链接，不参与默认主机构建。

板级参考：[GPIO 与引脚复用](docs/M1_GPIO_PINMUX.md) · [电源管理](docs/M1_POWER.md) · [时钟与复位](docs/M1_CLOCK_RESET.md) · [看门狗与复位诊断](docs/M1_WATCHDOG.md) · [证据索引](docs/M1_EVIDENCE.md)。文档中的暂定字段不代表 SDK 已实现相应驱动。

[SDK 目录与发展规划](docs/SDK_STRUCTURE.md) 说明现有模块、未来目录布局和新增代码的归属。

**参与开发：** 从[贡献指南](CONTRIBUTING.md)开始。SDK 可单独构建和测试，不需要相机、原厂镜像或 YILoader。

[单扇区交接与验收接口](docs/SD_PROBE.md)：提供固定容量轨迹和可整体保存的单扇区结果；已通过主机模型测试，尚缺经实板验证的独占访问实现。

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

SD 源码、公共头和测试模型分别位于 `bsp/sd/src/`、`bsp/sd/include/bsp/` 和 `bsp/sd/model/`。应用仍使用 `#include <bsp/m1_sd.h>` 和 `#include <bsp/sd_poll.h>`；链接 `BetterM1::BSP` 时会自动加入公共头目录。启动层承担供电、引脚、时钟及独占访问交接。先读[接口约定](docs/m1_sd_config.md)，再看[外设参考](docs/M1_SD.md)和[BSP 目录](bsp/README.md)。测试模型不链接进库。
