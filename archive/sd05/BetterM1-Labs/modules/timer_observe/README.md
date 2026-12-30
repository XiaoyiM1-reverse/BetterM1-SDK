# 3.2-f2 · 通道 5 只读采样

在 Labs 目录运行 `python -B modules/timer_observe/observe.py`，依赖并列 SDK、YILoader、ARM GNU、Unicorn。仅取新批次 `observe/observe.zip`，另存同目录 MANIFEST.json。对备份后的 FAT32 测试卡替换根目录配对文件，移走旧 LCDFAT.BIN，断开 USB 冷启动，取景稳定后半按松开一次，待写卡结束后关机取回报告。异常或无报告时停止。

`python -B modules/timer_observe/observe.py decode MANIFEST.json LCDFAT.BIN`。512 B 报告字 64–69 为 TIM5、标签、入口 SP、控制、总差、出口状态；70–101 为 16 对计数和相邻差，首差为零。采样不主动改变 I/F，只读 SDK 通道 5；不访问其他计时通道。模拟覆盖回卷、读地址序列和报告损坏；实机连续采样不保证跨回卷，不做外部标频。仅最终报告由宿主保存。
