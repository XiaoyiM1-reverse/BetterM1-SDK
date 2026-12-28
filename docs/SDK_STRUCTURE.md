# BetterM1 SDK 目录与发展规划

SDK 是独立开发、构建、测试和发布的仓库。应用和实验工程引用 SDK，SDK 不依赖这些工程。正式实现只在 SDK 中维护一份。

新增组件前查阅[组件选型、开发路线与存储/RAM 预算](SDK_ROADMAP.md)。候选库不属于当前构建依赖。

## 当前结构

- [core/include/core/](../core/include/core/)：ARM 内核操作。公共引用形式为 `#include <core/m1_cpu.h>`，不依赖板级地址。
- [MMIO](M1_MMIO.md) 与 DMA1 只读状态访问为头内联实现，保留 SD 源文件单独编译能力。[Timer](M1_TIMER.md) 实现在 [bsp/timer/](../bsp/timer/)，计数源由调用者提供。主机已验证访问偏移、字段与回绕算法，未验证硬件时钟。
- [startup/](../startup/)、[linker/](../linker/) 与 [hello_world](../examples/hello_world/)：通过 ARM926EJ-S 无运行库交叉链接，仅使用测试 RAM 布局，未实板启动。

- [BSP](../bsp/README.md)：按外设分类。通用的 MMIO 与 DMA1 定义留在 [bsp/include/bsp/](../bsp/include/bsp/)，[Timer](../bsp/timer/) 单列；[SD 子树](../bsp/sd/README.md) 集中放置板级适配、协议、探针、证据 API，以及主机的控制器/窗口/DMA 模型。SD 的公共头位于 [bsp/sd/include/bsp/](../bsp/sd/include/bsp/)，模型位于 [bsp/sd/model/](../bsp/sd/model/)，不链接进正式库。
- [tests/](../tests/)：控制器模型、轮询故障和[访问窗口判读](../tests/test_sd_window.c)测试。主机测试与独立实板验收分开记录。
- [docs/](./)：[SD 外设参考手册](M1_SD.md)、[DMA 外设参考手册](M1_DMA.md) 和 [配置与接口约定](m1_sd_config.md)。
- [CMakeLists.txt](../CMakeLists.txt)：定义 `BetterM1::BSP` 和独立测试。构建及接入方法见[仓库首页](../README.md)。

## 目标目录树

下图是规划，不是已交付功能清单。SD 已归入 `bsp/sd/`；其余目录在有对应实现、示例或文档时再创建。

```text
BetterM1-SDK/
├── bsp/                     M1 板级支持
│   ├── include/bsp/         对外头文件与板级配置
│   ├── clock/               时钟与分频
│   ├── gpio/                引脚复用与 GPIO
│   ├── uart/                串口
│   ├── timer/               定时器
│   ├── dma/                 DMA 控制器与通道
│   ├── sd/                  SD 主机与板级适配（src/、include/bsp/、model/）
│   ├── lcd/                 显示屏
│   ├── keys/                按键
│   ├── power/               电源管理
│   └── sensor/              图像传感器
├── core/                    CPU、异常、中断与缓存
├── startup/                 启动入口与运行环境初始化
├── drivers/                 不依赖 M1 板级地址的通用驱动
├── middleware/              文件系统等中间件
├── third_party/             固定版本的第三方源码与许可；移植层放 middleware/
├── linker/                  目标内存布局与链接脚本
├── cmake/                   ARM 交叉编译工具链配置
├── tools/                   面向 SDK 用户的开发工具
├── examples/                可独立构建的示例
│   ├── hello_world/         最小应用
│   ├── led_blink/           指示灯控制
│   ├── sd_read/             SD 卡读取
│   └── lcd_test/            屏幕显示
├── templates/               新项目模板
├── tests/                   单元测试与硬件测试
├── docs/                    接口、硬件参考与开发教程
├── CMakeLists.txt           统一构建入口
├── CHANGELOG.md             发布记录与兼容性变更
├── LICENSE                  选定许可后加入
└── README.md                项目入口与快速上手
```

## 新增模块的归属与验收

1. **区分板级实现与通用逻辑。** 依赖 M1 寄存器、时钟或引脚的代码放在 `bsp/`。可跨板复用的协议逻辑放在 `drivers/`，通过接口访问板级资源。示例只调用公开接口，不复制驱动源码。
2. **保持 SDK 独立。** SDK 提供公共 API、驱动实现、接口说明、硬件参考和离线测试。安装所需工具链后，开发者只需克隆本仓库即可构建并运行主机测试，无需额外的固件或实验数据。
3. **保持接入兼容。** 拆分目录时同步更新 CMake 源文件列表、测试和文档。优先保持 `BetterM1::BSP` 及 `#include "bsp/..."` 不变；若需要破坏兼容性，给出迁移说明。
4. **分别验证主机与硬件。** 默认测试可在没有相机的环境运行。硬件测试需显式启用并注明板型、前置条件与通过标准。模块落地后更新本页的当前结构，分别标注模拟验证和实板验收结果。
