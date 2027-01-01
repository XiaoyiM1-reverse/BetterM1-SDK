# BetterM1 SDK

BetterM1 SDK 是面向小蚁 M1（ARM926EJ-S）的 C11 板级支持库。应用通过 CMake 按需静态链接外设驱动、文件系统和诊断组件。SDK 不包含完整冷启动流程；启动层负责供电、引脚复用、时钟配置和外设所有权交接。

**首次参与**：[在电脑上模拟 SD 卡读写失败](CONTRIBUTING.md#第一次贡献)。只需本仓库、CMake 和桌面 C 编译器，无需相机、固件或 ARM 工具链。

## 模块与构建选项

| CMake 目标 | 启用条件 | 功能与限制 |
|---|---|---|
| `BetterM1::BSP` | 始终构建 | SD 控制器、定时器、看门狗；见 [BSP 目录](bsp/README.md) |
| `BetterM1::Storage` | 始终构建 | [块设备接口](bsp/sd/include/bsp/blockdev.h)，依赖 BSP |
| `BetterM1::FatFs` | `BETTERM1_FATFS=ON` | [FatFs R0.16](middleware/fatfs/README.md)；只读构建另设 `BETTERM1_FATFS_READONLY=ON` |
| `BetterM1::ELF` | `BETTERM1_ELF=ON` | [ELF32 装载接口](middleware/elf/README.md) |
| `BetterM1::Log` | `BETTERM1_LOG=ON` | [RAM 日志](services/log/README.md)；主机 EasyLogger 适配选项为 `BETTERM1_LOG_HOST_EASYLOGGER` |
| `BetterM1::USBBoard` | `BETTERM1_USB=ON` 或 `BETTERM1_TINYUSB=ON` | [USB 板级接口](docs/M1_USB_BOARD.md)；物理后端须显式绑定 |
| `BetterM1::Debug`、`BetterM1::Health` | `BETTERM1_DEBUG=ON` | [协作式检查点](services/debug/README.md)、[栈与时基统计](services/debug/health/README.md) |

独立构建默认启用 FatFs、ELF、Log 和 Debug。作为子目录接入时，应用应在 `add_subdirectory` 前指定所需选项。

## 硬件参考

| 子系统 | 参考文档 |
|---|---|
| 处理器与总线 | [CPU](docs/M1_CPU.md) · [MMIO](docs/M1_MMIO.md) · [中断](docs/M1_INTERRUPT.md) · [缓存](docs/ARM926_CACHE.md) · [DMA](docs/M1_DMA.md) |
| 时钟与电源 | [时钟与复位](docs/M1_CLOCK_RESET.md) · [电源管理](docs/M1_POWER.md) · [GPIO 与引脚复用](docs/M1_GPIO_PINMUX.md) |
| 时基与诊断 | [Timer](docs/M1_TIMER.md) · [看门狗](docs/M1_WATCHDOG.md) · [事件记录](docs/TRACE_API.md) · [异常报告](services/crash/README.md) |
| 存储 | [SD 寄存器](docs/M1_SD.md) · [初始化条件](docs/M1_SD_CONFIG.md) · [所有权](docs/M1_SD_OWNER.md) · [单扇区诊断](docs/SD_PROBE.md) |
| USB 设备端 | [FOTG210](docs/M1_FOTG210.md) · [DCD](docs/USB_DCD.md) · [HAL](docs/M1_USB_HAL.md) · [CDC 生命周期](docs/CDC_LIFECYCLE.md) · [回显示例](docs/USB_QUICKSTART.md) |

未确认的寄存器字段不得作为写入依据。控制器访问权与文件系统卷所有权分别判定。启用写接口不表示调用方已取得介质写权限。

## CMake 接入

```cmake
add_subdirectory(BetterM1-SDK)
target_link_libraries(my_app PRIVATE BetterM1::BSP)
```

`BetterM1::BSP` 导出公共头目录。应用可使用 `<bsp/m1_sd.h>` 和 `<bsp/sd_poll.h>`。目标程序须使用目标工具链重新编译；交叉构建可指定 `-DBUILD_TESTING=OFF`。[RAM 入口示例](examples/hello_world/README.md)单独链接。

## 主机验证

环境要求：CMake 3.21 或更高版本、C11 编译器及对应构建工具。主机模型不访问物理设备，不验证实际总线时序、DMA 可见性或断电恢复。

```sh
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release -DBUILD_TESTING=ON
cmake --build build --config Release
ctest --test-dir build -C Release --output-on-failure
```

使用 Ninja 时也可依次运行 `cmake --preset host-debug`、`cmake --build --preset host-debug` 和 `ctest --preset host-debug`。

## 工程索引

[目录结构](docs/SDK_STRUCTURE.md) · [组件与仓库边界](docs/REPOSITORIES.md) · [贡献指南](CONTRIBUTING.md) · [SD05 版本矩阵](docs/SD05.md)
