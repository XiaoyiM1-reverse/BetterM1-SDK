# 离线回归与 SDK 选择

从 Labs 根目录运行；无需相机、实体卡或原厂文件。Python 3.10+，保持断言开启。主机层仅需标准库：

```sh
python -B tools/test_host.py
python -B tools/test_lab2d_storage.py
```

两组均应输出 `OK`。第二组只验证临时文件上的绑定与保护区，不依赖 SDK。ARM 层还需 CMake 3.21+、Ninja、Arm GNU Toolchain 和 `python -m pip install -r requirements-model.txt`。

## 联调：并列 SDK，PowerShell

预先在并列 BetterM1-Firmware 使用 `arm-local` 生成匹配的测试 MAIN.ELF。SDK 需包括块设备、FatFs、`middleware/elf/elf_loader.c` 和同目录头文件，以及 `tests/storage/make_fat32.py`。`YILOADER_SDK` 优先于 hint，以下操作在新终端执行。

```powershell
cmake --preset arm-local
cmake --build --preset arm-local
cmake --preset arm-local -B out/arm-local-lab1 -DYILOADER_EXPERIMENT=lab1
cmake --build out/arm-local-lab1
$env:YILOADER_SDK = $null
$env:YILOADER_SDK_HINT = 'out/arm-local/sdk-source.txt'
python -B tools/check_lab2c_flow.py
python -B build_lab2d_storage.py
# 将 <tag> 换成上一条打印的本轮目录名
python -B tools/check_lab2d_storage.py out/lab2d_storage/<tag>/M1PLUS.BIN
python -B build_lab2d_fat.py ../BetterM1-Firmware/build/arm-local/MAIN.ELF
```

- 默认和备选镜像应分别通过布局检查；宿主交接模型的正反例以脚本断言和退出码为准。
- 块设备模型的 `normal`、`wrap`、`already_on` 各应完成 36 批；注入错误需命中预期，`release` 抑制报告。
- 文件系统模型自动生成临时 FAT32 镜像。`normal` 和 `mbr` 应为结果 0、入口 0、两段核对通过；`corrupt`、`missing`、`deny_lock` 依次为 5、3、1；`release` 不产报告。检查退出码及产物目录。模型不执行 MAIN，也不测硬件时序。

## CI：固定 SDK

[工作流](../.github/workflows/checks.yml)在 Windows 和 Linux 跑主机测试。Linux ARM 作业使用[构建配置锁定的 SDK](../cmake/BetterM1SDK.cmake)，首次拉取需要 Git 与网络。以下在独立 shell 中运行：

```sh
cmake --preset arm-release -B out/arm-lab1 -DYILOADER_EXPERIMENT=lab1
cmake --build out/arm-lab1
cmake --preset arm-release
cmake --build --preset arm-release
YILOADER_SDK="$(cat out/arm-release/sdk-source.txt)" python -B tools/check_lab2c_flow.py
```

固定版本的 CI 作业只覆盖镜像布局和宿主交接模型，不覆盖块设备及 FAT32/ELF 的 ARM 联调。更新固定版本前，确认 SDK 和匹配的 Firmware 输入均可公开复现。若看到 `missing SDK ELF loader`，检查 SDK 选择和组件是否齐全，勿复制加载器到 Labs 或静默切换到本地副本。
