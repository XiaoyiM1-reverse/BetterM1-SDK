# 参与 BetterM1-SDK 开发

## 从一条主机测试开始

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
| YILoader（另一仓库） | 3.2-f2 宿主地址、实验入口、打包、报告解码、集成流程 |

接口或行为变化应同步补测试和文档。尤其要写清谁持有外设、哪些寄存器访问有副作用、哪些等待有上限、错误后缓冲与硬件状态如何处理。未验证的实板所有权保持拒绝；不要用模型的通过结果代替实板证据。

## 提交与评审

- 从 `main` 建短分支，一个改动聚焦一件事；提交前运行上述测试。避免顺带改报告格式、板级时序或历史实验。
- 提交说明写明动机、影响接口、实际运行的命令和结果，以及未覆盖项。涉及寄存器的改动附规格来源，并注明是资料、模型还是实测。
- 如影响 YILoader，提交互链、标明测试过的 SDK 和 workbench 提交号。优先先合入兼容的 SDK 接口，再让 YILoader 迁移；如必须同步，先在同一对提交上完成联调，再约定合并顺序，避免留下不可构建的组合。
- 不提交构建目录、固件镜像、个人校准数据或第三方参考快照。引入第三方代码时记录来源、版本、许可和改动；未明确项目许可和资产分发权之前，不把协作准备视为可公开发布。
