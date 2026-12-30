# CORE05 E · 3.2-f2 hosted runtime

从 BetterM1-Labs 执行，使用已有 ARM GNU 工具链和 Python Unicorn 环境：

```powershell
python -B modules/wdt_runtime/runtime.py            # return、busy-5000、yield-5000
python -B modules/wdt_runtime/runtime.py --all      # 13 套
python -B modules/wdt_runtime/runtime.py --profile yield-100
python -B modules/wdt_runtime/runtime.py decode <本次MANIFEST.json> <本次LCDFAT.BIN>
```

每个 `out/wdt-runtime/<批次>/<profile>/` 只取该目录同名 ZIP；内含根目录 M1PLUS.BIN 和 TEST.ELF 两件套。保留 PC 上的 MANIFEST.json。每次构建生成独立 tag，勿混用套件；同套重复运行不区分新旧报告，需先归档并移走旧 LCDFAT.BIN。MODEL-ONLY.bin 是模拟产物，不是硬件报告。先 return，若需对比再逐步增加负载。只做离线构建和模拟，无刷写、硬件测试或 Git 提交。

原 pair.regress 运行 ARM926 task → SD PIO 模型 → 只读 FAT32 → ELF 校验 → 释放存储窗口 → 别名同步 → guest → guard → OEM 保存。通过链接器 wrap 复制 guest 已有 RW 段首 48 字节至 512 字节报告的第 64–75 字（从零开始）；原 host 负责校验和及写盘。依次为 WDL1、tag、模式 0/1/2、目标 ms、入栈 SP、CPSR 低字节、时钟控制、起点、累计 ticks、循环数、让出数、运算结果。解码同时核对宿主阶段、ELF 大小和 CRC、tag、返回码与栈护栏。校验用于发现误配/损坏，不是身份认证。若未返回或 OEM 未保存则无新报告，不能据此归因于 WDT。

Lab1 不计时直接返回；Lab2 每轮做 32 步整数递推，busy 不主动休眠，yield 另调 3.2-f2 OEM dly_tsk(1)。两者都保留调度和中断，guest 不触碰 USB、WDT 或计时器配置。时钟沿用通道 5 的 12 MHz、模 12000000 假设，目标为含调度时间的累计时间，不是纯 CPU 时间。单次检测间隔超过半周期报错，完整漏圈不可检测；停钟有轮询上限，但 OEM 调用自身不返回无法靠该上限退出。使用加载器原有 64 KiB 保留区及 8 KiB guest 栈，无堆；忙算功耗和调度影响未实测。

模拟从接近回卷处开始，每次 guest 读计数器推进 1 ms；延时调用仅校验参数并记录次数。对 normal/MBR 均验证返回、运算结果及用时，每套另有 18 或 19 个解码反例。入口在压栈前要求 SP 精确等于 0x415F4000；解码拒绝超过每次采样 6000000 ticks 上限的累计值。模拟不测真实耗时、抢占、OEM 调度、看门狗阈值或实际写盘。

仅 3.2-f2，先备份 FAT32 测试卡并归档旧报告。仅解压 return 配对包至卡根，安全弹出；断开 USB、关闭无线，取景稳定后半按松开一次。等待写卡结束后正常关机，读卡器取回根目录 LCDFAT.BIN。重启、无报告或取景异常时停止，勿连续触发或提高负载。长时档须另行评估；本实验不验证独立喂狗。
