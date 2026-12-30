# CORE05 Lab3 · 3.2-f2 单次 I/F 窗口

从 BetterM1-Labs 运行（同级 SDK、YILoader，ARM GNU、Python Unicorn）：

```powershell
python -B modules/irq_window/window.py           # 默认仅基线
python -B modules/irq_window/window.py --all     # 另做三档离线模拟
python -B modules/irq_window/window.py decode <本次MANIFEST.json> <本次LCDFAT.BIN>
```

首次上机候选 `out/irq-window/<批次>/baseline/baseline.zip` 内有同批 M1PLUS.BIN 与 TEST.ELF；另存对应 MANIFEST.json。默认及 `--all` 不打包屏蔽档。基线实机通过后，`--package-fiq` 可单独生成 `fiq/fiq.zip`（仅屏蔽 FIQ，目标 100 µs，预期 13→53→13）。FIQ 通过后，`--package-irq` 单独生成 `irq/irq.zip`（仅屏蔽 IRQ，目标 100 µs，预期 13→93→13）。两个单独屏蔽档均通过后，`--package-both` 单独生成 `all/all.zip`（联合屏蔽，目标 100 µs，预期 13→D3→13）。完成依据是新报告而非提示音。每次构建随机 tag，勿混用；同套重跑前应移走旧 LCDFAT.BIN。MODEL-ONLY.bin 是模拟输出而非硬件证据。异常、重启或缺报告时停止，不据此归因 WDT，不升级到下一档。

沿用 wdt_runtime 的配对构建流程、cdc_physical 的链接脚本、加载器及 pair.regress。宿主走 SD PIO、只读 FAT32、ELF CRC 和别名同步；释放存储窗口后进入 guest。仅接受 ARM SVC、I/F 均开、入口 SP=0x415F4000。baseline 不写 CPSR；irq/fiq/all 用 SDK save 增加 0x80/0x40/0xC0，所有窗内出口统一 restore 原 I/F，并核对 CPSR 低字节。窗口无 OEM 调用、无外设写，不喂狗。返回后才由宿主保存报告。

通道 5 只读控制和计数，按 12 MHz、模 12000000 估算。目标 1200 ticks（100 µs），最多 4096 次轮询。计数越界、控制变化、差值超过半周期、轮询耗尽均报错。起止读数不含屏蔽/恢复指令开销；抢占可延长窗口，整圈漏采不可见，迭代上限不保证总线挂死时退出，也不是硬实时上限。沿用 64 KiB 保留区含 8 KiB 栈，无堆；本次 ARM -Os 的 guest text 基线 512 B、屏蔽档 532 B，data 60 B、BSS 4 B。忙等功耗、真实时延、调度及 WDT 影响未实测。

512 B 小端报告第 64–78 字（零基）为 IFW3、tag、掩码、目标 ticks、入口 SP、进入前 CPSR 低字节、保存 I/F、窗内及恢复后 CPSR 低字节、控制寄存器、起点、终点、差值、轮询数、故障码（0 正常，1 状态、2 起点、3 采样、4 大跳、5 超限、6 恢复）。解码仅接受宿主成功、校验和/配对/护栏/状态/时基一致的成功报告。校验用于检错，不是认证。

每档 11 个原加载场景，正常及 MBR 从回卷前 600 ticks 起步，每次推进 120 ticks，10 次退出；另测非法起点、控制变化、反向跳变和停钟，核对计数采样时的 I/F、返回状态和护栏，另有 26 个解码反例。模型不注入真实中断，不测硬件与写卡。
