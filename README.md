# BetterM1 SDK · 开发预览

面向 M1 的 C11 板级支持库。提供 ARM 内核操作、寄存器访问、计数与超时、DMA1 状态读取、SDHC 单扇区轮询读取及交接检查。尚未完成独立实板读取验收；本库不是可刷写固件。

参考手册：[CPU](docs/M1_CPU.md) · [MMIO](docs/M1_MMIO.md) · [Timer](docs/M1_TIMER.md) · [DMA](docs/M1_DMA.md) · [SD](docs/M1_SD.md)。[RAM 入口示例](examples/hello_world/README.md) 单独交叉链接，不参与默认主机构建。

[SDK 目录与发展规划](docs/SDK_STRUCTURE.md) 说明现有模块、未来目录布局和新增代码的归属。

[单扇区交接与验收接口](docs/SD_PROBE.md)：Lab2-C 离线验证，含固定容量轨迹和可整体保存的单扇区证据；尚缺实板取得和归还总线的实现。

[Lab2-C 固定记录日志核心](docs/M1_LC2_JOURNAL.md)：固定 64 B 槽、提交后校验和截断前缀读取，已通过主机测试和 ARM 目标交叉编译；尚未接入 YILoader/镜像，也不是实机 Lab2-C 证据。

[Lab2-C 恢复视图与受门控重启](docs/M1_LC2_RECOVERY.md)：只读判定上一轮日志，`UNFINISHED`/`NEEDS_COLLECTION`/`OWNERSHIP_UNKNOWN` 等状态阻止清零重跑；`COLLECTED` 只是日志标记，不证明报告已保存或所有权已恢复。纯软件层，主机测试 12/12，尚未接入镜像。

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

应用包含 `bsp/m1_sd.h` 和 `bsp/sd_poll.h`。启动层承担供电、引脚、时钟及独占访问交接。先读[接口约定](docs/m1_sd_config.md)，再看[外设参考](docs/M1_SD.md)和[BSP 目录](bsp/README.md)。测试模型不链接进库。
