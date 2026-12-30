# MON-01 · 托管 CDC 遥测

## 实机验证 · 3.2-f2 / C58676E4

Windows 单次连接 119.558 s，119 个连续心跳，设备报告相邻间隔均为 1001 ms。HELLO、STATUS、二进制 PING 通过。总线 126 帧 CRC 全部正确，设备 RX/TX 为 52/3431 B，与卡端计数一致。启动日志在 HELLO 前已到达总线，主机 JSONL 未记录该帧；其余 125 帧逐项一致。

轮询跨度 119999 ticks，305840 次轮询、38230 次让出。结束状态 returned，CDC 返回 0，时钟及门控恢复，未触发隔离。用户观察本轮无黑屏。未使用独立会话 ID；此结果不覆盖长时压力、重复插拔或在线执行。

## 适用范围

3.2-f2，FFFE:0CDC。沿用 SDK USB 板级准备、原厂任务让出和 120 秒会话上限。不是永久驻留。RX 每步最多 32 B，待发区 140 B，日志环 128 B（保留一个空字节）。打开 DTR 后输出启动日志，随后应答、发心跳；未接入在线 ELF。

## 构建与验证

从并列仓库的父目录运行 `python -B BetterM1-Labs/modules/monitor/build.py`。需 ARM GCC、Unicorn 和本地 SDK、YILoader。FS/HS 模型检查启动日志、两次心跳、HELLO、128 B PING、STATUS、归还与恢复。第二次心跳后加速到截止，不代表实测两分钟。

固定模块另测：`python -B BetterM1-Labs/modules/monitor_modules/check_receive.py` 使用紧凑链接的 1356 B Hello 验证 1–128 B 分片大小。`check_modules.py` 使用独立的普通链接样本进行 30 次 ARM 模拟调用。两者不是串口接收后执行；旧执行槽与常驻区重叠，不能直接共用。

## 实机步骤

备份卡与同名报告，将同批 M1PLUS.BIN 和 TEST.ELF 放到测试卡根目录。拔线冷启动，先运行 `python YILoader/tools/yilink/yilink.py --execute --jsonl mon01.jsonl`，取景稳定后半按松开一次，2–3 秒后接线。不要同时打开串口助手。等待会话结束，观察屏幕及取景，写卡结束后正常关机。保留 JSONL、抓包与 LCDFAT.BIN。异常重启或无响应时停止重复触发。

默认观察 135 秒；端口移除可能先于观察结束，退出码 1 需结合末次心跳与卡报告解释。用 `python BetterM1-Labs/modules/usb_hosted/active.py decode <MANIFEST.json> <LCDFAT.BIN>` 核对批次和恢复。端口消失不等于正常归还。
