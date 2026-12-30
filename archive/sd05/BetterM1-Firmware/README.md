# BetterM1-Firmware

小蚁 M1 自研相机固件的产品仓库，负责启动布局、应用、服务和界面。公共驱动来自 [BetterM1-SDK](https://github.com/XiaoyiM1-reverse/BetterM1-SDK)，与 [YILoader](https://github.com/XiaoyiM1-reverse/YILoader/blob/main/docs/MAIN-ELF.md) 通过 ELF32 和启动契约衔接，无相互源码依赖。

**仅供离线装载验证，禁止直接执行、刷写或改名为 M1PLUS.BIN。** 当前镜像定义 ELF 布局和启动自检，不提供完整的设备初始化、缓存交接、看门狗管理或 IPL 部署支持。

## 离线模型与自检

ELF32 小端 ARM `ET_EXEC`，两个 `PT_LOAD` 均在 `[0, 0x100000)`，物理地址等于虚拟地址。RX 段以地址 0 的八条 ARM 分支向量开始，复位跳至 `0x2000`，其余向量跳至 `halt`。RW 段按 4 KiB 对齐。装载器应原位复制 `.data`，并将段尾 `p_memsz - p_filesz` 清零。无 ROM 搬运步骤。

假设 RAM 可用且 CPU 处于特权 ARM 状态。入口屏蔽 IRQ/FIQ，设置 8 字节对齐的 4 KiB SVC 栈，另行清零 BSS，调用 `main` 后停在 `halt`。自检通过时 `boot_marker=1`、`boot_errors=0`；失败时 `boot_marker=0`，`boot_errors` 为以下位的组合：

| 掩码 | 失败条件 |
| --- | --- |
| `0x01` | `.data` 中 `data_cookie` 不是 `0x314d4244` |
| `0x02` | 启动后 BSS 标记或探针首尾非零（不验证装载器自身的清零行为） |
| `0x04` | `.rodata` 版本串 `BetterM1 offline v1` 首尾字符不符 |
| `0x08` | SDK `m1_timer_elapsed(UINT32_MAX, 0)` 回绕结果不是 1 |

## 构建

需要 CMake 3.21+、Ninja、Git、Arm GNU Toolchain（`arm-none-eabi-gcc` 和 binutils）。默认首次配置通过 FetchContent 获取固定提交的 SDK：

```sh
cmake --preset arm-release
cmake --build --preset arm-release
arm-none-eabi-readelf -hl build/arm-release/MAIN.ELF
```

联合开发时将 SDK 与本仓库并列，直接复用本地源码。另一个位置可在配置命令追加 `-DFETCHCONTENT_SOURCE_DIR_BETTERM1_SDK=/absolute/path/to/BetterM1-SDK`。

```sh
cmake --preset arm-local
cmake --build --preset arm-local
python3 tests/check_elf.py build/arm-local/MAIN.ELF
```

各自输出 `build/<预设名>/MAIN.ELF`、链接图 `MAIN.map`、段内容及反汇编 `MAIN.lst`、地址排序符号表 `MAIN.sym` 和 ELF 报告 `MAIN.readelf.txt`。最后一条命令用 Python 3 标准库检查文件布局，不执行 ARM 代码。CI 使用全新 `arm-release` 构建目录。两种预设均为 ARM926EJ-S、ARM 指令集、软浮点裸机配置。
