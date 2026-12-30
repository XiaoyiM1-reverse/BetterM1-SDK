# USB-SDK-01 · 托管 CDC 回显

## 适用条件

仅 3.2-f2，原厂 RTOS 继续运行。并列仓库 BetterM1-SDK `5a34f5dddcf6dd92bf208eed493ea90259cbea55`，YILoader `91978385fbda29054fbf68c6c1a7df0015e77ef7`。使用 ARM GNU 15.2.1 和历史 Unicorn 环境，运行 `python -B modules/usb_sdk/build.py`。本入口直接编译并列源码，不使用旧 FetchContent pin。输出到 `out/usb-sdk/<tag>`，用 `python -B modules/usb_hosted/active.py decode <MANIFEST.json> <LCDFAT.BIN>` 解码。

## 依赖和验证

[托管入口](../../platform/hosted_f2/entry.c)协调原厂调度、门控与资源。板级适配和报告留在本目录。SDK 提供物理驱动、TinyUSB、Echo 和 Trace。历史 [ARM 会话](../usb_hosted/check_active.py) 使用 Python 外设模型，独立于 SDK 寄存器单测。Trace 时标为轮询序号，128 条只存 RAM，512 B 报告仍记录分支、配置和异常摘要，不导出整个环。

## 操作时序

备份测试卡并移走旧报告，同批 M1PLUS.BIN、TEST.ELF 放根目录。断线冷启，关闭无线，等待取景稳定，半按松开，2–3 秒后插线。确认新端口后使用 [PC 回显工具](../../tools/usb_log/hosted_check.py)，先大后小，记录关闭重开、最后收发和设备移除时间。120 秒为会话上限目标，拔线、时基故障或轮询限额可提前结束。等待写卡结束再关机。黑屏或异常重启不重复触发，保留抓包、PC 日志和卡端报告（若有）。

## 判定

17 项每方向 6978 B 零差异为通信目标。枚举、DTR、回显、停机、原厂恢复和报告落盘分别验收。模型快进不证明真实驻留；无报告时不推断恢复。旧路径见 [历史基线](../usb_hosted/ACTIVE.md)。
