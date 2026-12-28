# 仓库边界与依赖管理

| 仓库 | 职责 | 依赖关系 |
|---|---|---|
| [BetterM1-SDK](../README.md) | 硬件接口、基础服务与中间件适配 | 不依赖下游工程 |
| [YILoader](https://github.com/XiaoyiM1-reverse/YILoader) | 装载策略、内存限制与启动交接 | 使用 SDK 的 ELF 和日志组件 |
| [BetterM1-Firmware](https://github.com/XiaoyiM1-reverse/BetterM1-Firmware) | 启动布局、应用与服务，生成 `MAIN.ELF` | 使用 SDK；不链接加载器实现 |
| [BetterM1-Labs](https://github.com/XiaoyiM1-reverse/BetterM1-Labs) | 宿主适配、构建工具、模型与回归测试 | 使用 SDK 和固件构建产物 |

## 依赖选择

消费者通过 CMake FetchContent 固定完整提交，不跟随远程分支。联合开发时，将 `FETCHCONTENT_SOURCE_DIR_BETTERM1_SDK` 设置为本地 SDK 的绝对路径。使用独立的构建目录，避免缓存覆盖发布配置。更新依赖时先发布兼容的 SDK，再更新消费者的固定版本，并在无本地覆盖的全新目录中构建。

## 兼容性

在 CMake `project()` 前选择交叉工具链。目标为 ARM926EJ-S，采用 ARM 指令集和软浮点 ABI。加载器与固件通过 ELF32 格式和启动契约衔接。第三方组件保留版本、许可和完整性标识，配置及适配层与上游源码分离。
