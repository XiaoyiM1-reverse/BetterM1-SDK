# Alpha3 B：同槽重复装载可见性（仅主机）

在本目录用 VS 2022 x64 Native Tools 命令行运行：

```bat
cl /nologo /std:c11 /W4 /WX /utf-8 /O2 visibility.c && visibility.exe
```

或 `cc -std=c11 -Wall -Wextra -Werror visibility.c -o visibility && ./visibility`。仅编译这个翻译单元：它重命名并运行[既有契约测试](../../test_cache_contract.c)的入口，复用其静态 `elf_publish`、`usb_submit`、`usb_release` 和范围遍历；无 SDK 构建变更。任何断言失败返回非零并报告行号。

按[交接规格](../../../../docs/ARM926_CACHE.md)，模型把 5 个独占的 32 B 行分给镜像（3 行）和 USB（2 行）。P=0x015da000 仅为模型索引原点。缓存写 MVA 0xc15da000；非缓存写视图 0x415da000；低 VA 取指假设 PID=1，MVA 0x035da000。P 不代表 PA、设备总线地址或板上可用内存。

同一模型不复位，交替写 A/B 共 100 次；每四轮第三轮改走非缓存视图，先处理旧缓存别名。两套固定 A32 指令字从偏移 28 跨行（`mov/add/bx lr`），比较两整行取指内容、RAM 和第三行初始化数据及零尾，包括 A 的 0x55 被 B 清零。失败对照独立预热 A 再写 B，**要求观测到指定错误内容**，而非仅检查回调计数：

| 注入 | 模型应观察到 |
| --- | --- |
| 漏 D clean 或漏 drain | RAM 仍为 A，取指 A/A |
| 漏外部同步或用原低 VA 失效 I | RAM 已是 B，取指 A/A |
| 漏预取同步 | 取指 A/B |
| D clean 漏数据行 | 取指 B/B，零尾仍含 0x55 |
| I 失效漏第二行 | 取指 B/A |
| 非缓存写前漏旧 D 别名清理 | 迟到写回把 B 第一行覆盖为 A |
| USB OUT 未停止 / 漏后置失效 | 前者保留设备所有权且无 READ；后者注入的旧干净行仍可读 |
| USB IN 漏 drain | 设备在 START 后见旧零值 |

这是确定性反例，不是 ARM 仿真器。假设 D 回写、CPU 写缓冲只在 drain 提交、指令侧需要显式外部同步、首行预取可保留、OUT 可注入旧标签；故障未必每次在硬件复现。只比较字节，不执行指令、解析 ELF、验证实际 BSS 复制或建立页表；不模拟替换策略、异步竞争、控制器时序及停止判据。无板端 RAM/Flash 开销、CP15、MMIO、真实 DMA 或硬件提交。仍需独立确认板上映射、权限、FCSE、总线可见性、专用槽所有权与 DMA 静默，并实测冷热重载和返回。
