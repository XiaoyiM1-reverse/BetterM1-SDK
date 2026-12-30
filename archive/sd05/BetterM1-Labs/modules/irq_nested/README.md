# CORE05 Lab3 · 3.2-f2 嵌套 I/F 窗口（离线候选）

从 BetterM1-Labs 运行。需要同级 BetterM1-SDK、YILoader、PATH 中的 ARM GNU 工具链和 Python Unicorn：

```powershell
python -B modules/irq_nested/nested.py
python -B modules/irq_nested/nested.py decode out/irq-nested/<批次>/MANIFEST.json out/irq-nested/<批次>/MODEL-ONLY.bin
python -B modules/irq_nested/nested.py decode out/irq-nested/<批次>/MANIFEST.json <同批LCDFAT.BIN>
```

成功构建才生成 `out/irq-nested/<批次>/irq-nested-candidate.zip`，只含配对的 `M1PLUS.BIN` 和 `TEST.ELF`；清单单独保存，每次构建随机 tag。`MODEL-ONLY.bin` 只是 ARM 模拟结果。无设备访问、未写卡、无硬件验证、未测实际 IRQ/FIQ 抢占；本候选不代表发布或上机批准。

## 顺序、测量与故障退出

一次 guest 调用按此顺序运行：baseline、IRQ、FIQ、ALL、IRQ/ALL、FIQ/ALL、IRQ/IRQ、FIQ/FIQ、ALL/IRQ、ALL/FIQ、IRQ/FIQ、FIQ/IRQ。左项是外层，右项是内层。入口沿用 hosted 模块 ABI，要求 ARM SVC、I/F 均开、SP=0x415f4000。baseline 不写 CPSR。通过 SDK save 增加屏蔽位，嵌套按内层再外层恢复；逐项核对 CPSR 低字节及 SDK 返回的两份 I/F 保存值。重复或被外层包含的掩码仍实际调用 save/restore，模拟核对实际 MSR 次序。

每项只有一个 1200 ticks（估算 100 µs）目标：起点在外层 save 之后，内层在相对起点达到 300 ticks 时进入，达到 900 ticks 时退出，最终在 1200 ticks 之后恢复外层。单层和基线只等待 1200 ticks。计数跨越内层分界并耗尽内层或外层剩余预算时失败；全项共享 4096 次轮询上限。时基沿用 `irq_window` 的只读通道 5，接受控制 0xb71b0010 或 0xb71b0050，按 12 MHz、模 12000000 计算。拒绝越界、控制改变、相对时间倒退或超过半周期、停钟及状态异常。故障只清理已进入层次，记录首错和恢复异常，返回失败，不运行后续项；若保存值错，清理使用对应层独立验证过的 I/F 快照。

起止采样不含外层 save/restore 开销，轮询误差、抢占与总线停顿都可能延长真实时间，整圈漏采不可见；此目标不是硬实时上限。屏蔽窗口内无 OEM 调用、不碰外设写寄存器、不喂狗；报告在 guest 退出后由原宿主写一次。保留 64 KiB guest 区（含 8 KiB 栈）、无堆；具体代码、数据大小见清单，逐函数静态栈见编译生成的 `.su`。耗电、时延与 WDT 影响未作硬件测量。

## 同一个 512 B 最终报告

宿主头、返回值、护栏及第 127 字加法校验和保持不变；小端第 64–66 字是 IFN1、tag、初始计时器控制字。第 67–126 字按固定顺序每项 5 字：

| 相对字 | 内容 |
|---:|---|
| 0 | 由低至高四个字节：进入前 CPSR、外层 CPSR、内层 CPSR、内层恢复后 CPSR |
| 1 | 由低至高四个字节：外层恢复后 CPSR、外层保存值、内层保存值、故障码 |
| 2–3 | 起点、终点计数 |
| 4 | 低 16 位轮询数；高 16 位的 bit 0/1 分别表示内/外层恢复偏差 |

非嵌套项的内层字段为零。故障码 0–11 依次为 `ok/before/outer_save/start/sample/jump/stopped/inner_budget/inner_save/inner_restore/outer_restore/final_ctrl`，后续未执行行保持为零。解码只有在配对、校验、护栏、每一项的 CPSR/保存值/计时和 guest 返回都通过时返回成功，否则以非零退出并指出可定位的失败。校验用于检错，不是认证。

构建复用 `irq_window` 的配对方案和 `cdc_physical` 的 ARM/FAT/ELF 回归。模型验证普通卡和 MBR 路径下的 12 项轨迹（回卷前 600 ticks 启动、每次推进 120 ticks）；另注入时基、控制、掩码、保存值、恢复异常，核对故障轨迹、停止和返回护栏；解码反例在正常报告上重算校验和验证字段约束。
