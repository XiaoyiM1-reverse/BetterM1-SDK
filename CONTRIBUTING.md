# 参与 BetterM1-SDK 开发

## 第一次贡献

只改一个测试就可以提交 PR。以下示例模拟相机写卡中途失败，不操作真实磁盘。克隆本仓库后在根目录运行：

```sh
cmake -S . -B build-first -DBUILD_TESTING=ON -DBETTERM1_FATFS=OFF
cmake --build build-first --config Release --target test_blockdev
ctest --test-dir build-first -C Release -R '^blockdev$' --output-on-failure
```

预期输出：`1/1`、`Passed`。打开 [test_blockdev.c](tests/test_blockdev.c)，`disk.data` 是四个模拟扇区，`fail_at` 指定第几次访问失败。试着增加一个边界用例：连续写四个扇区，最后一个失败时，验证前三个扇区的内容、已完成计数和最后一个扇区的原值。改完重跑后两条命令。

如果只想报告现象，也可提交 Issue，写明操作、预期、实际结果和复现条件。无需先定位到驱动代码。

## 完整主机回归

先准备 Git、CMake 3.21+、原生 C11 编译器及其构建工具（例如 GCC/Clang 与 Make/Ninja，或 Windows 上的 Visual Studio C++ 工具）。下面命令在 SDK 仓库根目录运行，不接触相机或存储卡。若机器上默认选中的不是原生工具链，请通过生成器或原生开发终端选择它；这里不要用 `arm-none-eabi-gcc`。

```sh
git switch -c sdk/describe-change
cmake -S . -B build-host -DCMAKE_BUILD_TYPE=Release -DBUILD_TESTING=ON
cmake --build build-host --config Release
ctest --test-dir build-host -C Release --output-on-failure
```

建议首个任务：在 `tests/` 给现有 SD 轮询模型补一个失败返回测试，或改进公开头文件的接口说明，并附上测试记录。没有硬件也可独立提交和评审。

## 代码放在哪

| 归属 | 内容 |
| --- | --- |
| `core/` | CPU、MMIO 等不依赖 YILoader 的底层接口 |
| `bsp/` | M1 板级适配、SD、时基、DMA；SD 公共头在 `bsp/sd/include/bsp/` |
| `bsp/sd/model/`、`tests/` | 合成控制器模型与原生回归；模型不进入固件库 |
| `middleware/`、`services/` | 通用组件及可选服务 |
| YILoader | 容量策略、装载及交接契约 |
| BetterM1-Labs | 宿主适配、测试工具、打包与报告解码 |

接口或行为变化应同步补测试和文档。写明外设所有权、寄存器访问副作用、等待上限、失败后的缓冲区有效性与硬件状态。所有权未确认时禁止操作外设。

板级参考按模块概述、功能、寄存器和编程限制组织。寄存器表列出偏移、位段、访问属性、复位值与副作用。缺少规格时注明未知，禁止用读回值代替复位值。正文只保留可复用约束和公开引用；日期、样本编号、运行日志及内部分析记录单独归档。

## 提交与评审

- 从 `main` 建短分支，一个改动聚焦一件事；提交前运行上述测试。
- 提交说明写明动机、影响接口、实际运行的命令和结果，以及未覆盖项。涉及寄存器的改动附规格来源，并注明是资料、模型还是实测。
- 跨仓变更先合入向后兼容的 SDK 接口，再更新消费者的依赖版本，保持各仓独立构建。
- 不提交构建目录、固件镜像、个人校准数据或第三方参考快照。引入第三方代码时记录来源、版本、许可和改动；未明确项目许可和资产分发权之前，不把协作准备视为可公开发布。
