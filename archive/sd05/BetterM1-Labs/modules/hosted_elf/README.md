# SD/FAT32 → TEST.ELF → 调用及返回：仅模型

要求：并列的 BetterM1-SDK、YILoader、BetterM1-Labs 仓库，GNU ARM 交叉工具链、CMake、Ninja 和 Python Unicorn（见 [模型依赖](../../requirements-model.txt)）。从这些仓库的共同父目录运行：

```powershell
cmake -S YILoader -B YILoader/out/hosted-model -G Ninja `
  "-DCMAKE_TOOLCHAIN_FILE=$($PWD.Path)/YILoader/cmake/arm-none-eabi.cmake" `
  "-DFETCHCONTENT_SOURCE_DIR_BETTERM1_SDK=$($PWD.Path)/BetterM1-SDK" `
  -DCMAKE_BUILD_TYPE=Release -DYILOADER_HOSTED_MODEL=ON
cmake --build YILoader/out/hosted-model --target yl_hosted_model
python -B BetterM1-Labs/modules/hosted_elf/run_model.py `
  --loader YILoader/out/hosted-model/hosted/yl_hosted_model.elf
```

回归复用 [现有模块 ELF 夹具](../elf/README.md) 和 SDK 的 FAT32 扇区生成器。它独立编译 `TEST.ELF`，读取其长度和 CRC32，然后从模型 SD 的 FAT32 根目录读取模块原始 ELF；宿主不会把 `TEST.ELF` 直接写到目标模块槽。临时文件使用普通磁盘目录并在测试退出时清理。读取器只接受模型 `CMD17`，不会挂载或写物理设备，也不会生成 `M1PLUS.BIN`、引导文件或可用卡包。

| 用例 | 验证 |
|---|---|
| `normal`、`mbr` | FAT32 superfloppy 和 LBA 8192 分区均通过；实际 ARM 模块入口命中一次，日志 `hello`，返回 `42` |
| `negative` | 同一独立模块返回 `-12`，与装载器状态分开报告 |
| `missing`、`wrong_size`、`bad_crc`、`invalid_elf`、`timeout` | 分别在打开、长度、CRC、ELF 格式或 SD 数据读取失败；不进入模块，槽内容保持原值 |
| `reload` | 复用同一 CPU 模型，再次成功执行；不继承前次模块数据或失败的 FAT 绑定 |

成功路径检查 `PT_LOAD` 字节、BSS 清零、段间空隙、模块栈对齐、两处哨兵及宿主栈/保留寄存器恢复；用模拟器页权限禁止从数据区或栈取指。历史 D2 的 FAT32/ELF 隔离装载证据参见 [Lab2-D](../../docs/LAB2D.md)；此处新增的是模型执行证据，不涵盖真实 SD 时序、相机调度、取指权限、缓存一致性或 MMU 配置。
