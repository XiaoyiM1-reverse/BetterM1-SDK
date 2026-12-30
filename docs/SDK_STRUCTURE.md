# BetterM1 SDK 目录与构建目标

USB 后端选择见 [HAL](M1_USB_HAL.md)。`bsp/usb/fotg210` 提供 `BetterM1::FOTG210`，`board/physical` 提供 `BetterM1::USBPhysical`，`examples/usb_echo` 提供 `BetterM1::Echo`。`services/trace` 的 `BetterM1::Trace` 独立于协议栈和日志。

SDK 独立构建、测试和发布。应用通过公共头文件和 CMake 目标接入，宿主适配、镜像来源与启动策略由应用负责。构建步骤见[仓库首页](../README.md)，组件选型与增量预算见[开发路线](SDK_ROADMAP.md)。

## 当前结构

[顶层构建配置](../CMakeLists.txt)始终提供 BSP 和 Storage。FatFs、ELF 和 Log 在独立顶层构建时默认开启，作为子目录引入时默认关闭。EasyLogger 格式化层默认关闭。

| CMake 目标 | 目录 | 启用条件与依赖 |
|---|---|---|
| `BetterM1::BSP` | [bsp/](../bsp/README.md)、[core/](../core/include/core/) | 基础库，提供 CPU、MMIO、Timer 和 SD 接口 |
| `BetterM1::Storage` | [bsp/sd/](../bsp/sd/README.md) | 块设备层，公开依赖 `BetterM1::BSP` |
| `BetterM1::Memory` | [bsp/memory/](../bsp/memory/README.md) | `BETTERM1_MEMORY`；地址与区域检查 |
| `BetterM1::USB`、`BetterM1::USBBoard` | [bsp/usb/](../bsp/usb/README.md) | `BETTERM1_USB` 或 `BETTERM1_TINYUSB`；控制器与板级接口 |
| `BetterM1::USBModel` | [bsp/usb/model/](../bsp/usb/model/) | 启用 USB 且非交叉构建 |
| `BetterM1::TinyUSB`、`BetterM1::CDC` | [middleware/tinyusb/](../middleware/tinyusb/README.md) | `BETTERM1_TINYUSB`；单实例 CDC ACM |
| `BetterM1::USBLog` | [services/usb_log/](../services/usb_log/README.md) | `BETTERM1_TINYUSB` 与 `BETTERM1_LOG` 同时开启 |
| `BetterM1::FatFs` | [middleware/fatfs/](../middleware/fatfs/README.md) | `BETTERM1_FATFS`；通过 `diskio` 访问 Storage。`BETTERM1_FATFS_READONLY=ON` 同时移除 FatFs 写接口与 `disk_write` |
| `BetterM1::ELF` | [middleware/elf/](../middleware/elf/README.md) | `BETTERM1_ELF`；独立的 ELF32 校验与隔离装载库，不依赖 BSP、FatFs 或 libc |
| `BetterM1::Log` | [services/log/](../services/log/README.md) | `BETTERM1_LOG`；固定容量 RAM 字节队列，无动态分配或 libc 依赖 |
| `BetterM1::EasyLogger` | [services/log/](../services/log/)、[third_party/easylogger/](../third_party/easylogger/) | 需开启 Log。原生构建使用 `BETTERM1_LOG_HOST_EASYLOGGER`，交叉构建使用 `BETTERM1_LOG_ARM_EASYLOGGER`；ARM 最终链接需提供 libc |

### 平台层

- [core/include/core/](../core/include/core/)：ARM 内核操作，使用 `#include <core/m1_cpu.h>`，不依赖板级地址。
- [bsp/include/bsp/](../bsp/include/bsp/)：[MMIO](M1_MMIO.md) 与 [DMA1](M1_DMA.md) 只读状态访问采用头文件内联实现。[Timer](M1_TIMER.md) 位于 [bsp/timer/](../bsp/timer/)，计数源由调用方提供，实际时钟频率需由平台确认。
- [bsp/sd/](../bsp/sd/README.md)：SD 主机、轮询传输、探针、独占准入与块设备。公共头位于 [include/bsp/](../bsp/sd/include/bsp/)。[控制器、访问窗口与 DMA 模型](../bsp/sd/model/)仅用于主机测试，不链接进目标库。
- [startup/](../startup/)、[linker/](../linker/) 与 [hello_world](../examples/hello_world/)：提供 ARM926EJ-S 裸机启动与链接示例。示例 RAM 布局仅供交叉链接，不定义实板可用地址范围。

### 中间件与服务

- **文件系统。** [FatFs 上游源码](../third_party/fatfs/)与 SDK 适配层分离。调用方负责绑定块设备、挂载、同步与卸载，设备生命周期须覆盖所有挂载对象。底层端口参数见 [SD 配置与接口约定](M1_SD_CONFIG.md)。
- **ELF。** [elf_loader.h](../middleware/elf/elf_loader.h) 提供 `yi_elf_plan`、`yi_elf_load` 和固定 LBA 读取适配器。调用方提供稳定的读取接口、预期 CRC-32、地址映射和隔离 RAM；库不执行入口或接管硬件。
- **Log。** [betterm1/log.h](../services/log/include/betterm1/log.h) 提供初始化、非阻塞写入、排空和丢弃计数。主循环调用 `betterm1_log_drain()` 向回调输出字节。回调不得重入，调用方须串行化并发访问。格式化与日志传输可独立配置。

### 测试与文档

[tests/](../tests/) 包含平台、块设备和文件系统测试。ELF 和 Log 的测试随组件维护。原生构建启用 `BUILD_TESTING` 后通过 CTest 运行；交叉编译不运行主机测试。硬件验收需另行确认板型、资源归属、前置条件与通过标准。

[docs/](./) 收录外设参考、接口约束与规划。可从 [SD 主机](M1_SD.md)、[USB 控制器](USB_DCD.md)、[CDC 生命周期](CDC_LIFECYCLE.md)、[DMA](M1_DMA.md) 和 [CPU](M1_CPU.md) 查阅平台要求。

## 新增模块的归属与验收

| 模块 | 目录约定 |
|---|---|
| CPU 与板级支持 | 架构相关操作置于 `core/`；依赖 M1 寄存器、时钟或引脚的实现按外设划分至 `bsp/` |
| 通用驱动 | 可跨板复用的驱动规划置于 `drivers/`，通过接口访问平台资源 |
| 中间件与服务 | 文件系统、镜像解析和协议栈适配置于 `middleware/`；日志等公共服务置于 `services/` |
| 第三方源码 | `third_party/` 保留固定版本、来源和许可，SDK 适配代码与上游源码分离 |
| 示例与工具 | `examples/` 只调用公共接口；主机开发工具规划置于 `tools/`，不进入设备镜像 |

新增组件时同步更新 CMake 目标、公开头文件、主机测试与文档。保持 `BetterM1::BSP` 及 `#include <bsp/...>` 接入方式稳定；如需破坏兼容性，应提供迁移说明。默认主机测试不依赖相机、外部固件或其他工程。
