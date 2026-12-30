# 3.2-f2 · TEST.ELF 隔离装载候选（staging-only）

只验证 **读卡 → 地址换算 → 私有缓冲区重建 → 归还后 OEM 报告**。不转入 ELF；不用于测试 `hello` 或返回值 42。

## 实机结果

`195af9cf` 对应的 512 B 报告已通过配对摘要、DFAT 补和、STG1 标签和装载检查。`staging_passed=True`，两段均核验、成功读取 28 个扇区请求（可能重复读同一扇区），恢复和主机错误字段均为 0；操作者报告无异常。报告 SHA-256 为 `d0d6d8e05e56ad644ab7aac0db11c780ed687cd1bc3bd0777c1aecc50542f671`。仅验收本次实机隔离装载，未执行 ELF。

## 相对 D2 的增量

[D2](../../docs/LAB2D.md) 的 MAIN 入口为 0，20 KiB 零基缓冲区。本包用 [hosted 模型](../hosted_elf/README.md) 同源的 `module_entry.c` 和 `module.ld` 重编 TEST（不是直接复制旧 TEST.elf）。入口固定 0x015e2000；SDK ELF reader 只允许逻辑区间 `[0x015e2000,0x015e6000)`，无别名转换规则；用 16 KiB 私有数组加相对偏移重建，不把 ELF 地址转指针，不分配模型模块栈。先填 0xcc，再要求两个 PT_LOAD 依次是页首 RX、RW，各不超过一页，复读比较文件字节并检查零尾（RW 必须有 BSS）。只打开 TEST，不再抽样根目录项。校验长度、CRC32（非认证）、关闭和卸载；任何错误丢弃装载结果。每次只借一个扇区，预算 512 次。

## 离线复现

Labs 根目录执行，依赖并列 SDK、YILoader/module、Arm GNU 工具链、Python 和 Unicorn 2.1.4。保持断言开启；新建随机 tag，勿跨轮混用。编译器启用 `-Wall -Wextra -Werror`。输出目录中只有配对的两个大写文件用于候选，其他文件留在主机。

```powershell
python -B modules/elf_card/build.py
Get-FileHash out/elf-card/<tag>/M1PLUS.BIN,out/elf-card/<tag>/TEST.ELF
```

本轮 `195af9cf`，SHA256（另见该目录 MANIFEST.json）：

|文件|字节|摘要|
|---|---:|---|
|M1PLUS.BIN|41472|`15f74ff10ef3a0adf012fc841f0250fe1bfdcd6497327748d80ccc1193f115c7`|
|TEST.ELF|9036|`ffb7aea8c27b1a9dc33185664b37386b9620c9df65fa12d35170da638c7f178e`|

Unicorn 直接进入同一 D2 task，模拟 SVC、定时器、挂载状态、SD 寄存器与 OEM 回调。superfloppy / MBR 通过（46 / 47 次读），CRC 损坏、缺文件、长度错误分别 result=5、3、4，锁拒绝、DMA 忙、超时均 1，GIVE 失败无报告。模型检查放锁前寄存器恢复、POST/SAVE 时无锁且调度已恢复；不覆盖真实调度、OEM 持久化、别名一致性、时序和功耗。未触碰设备。

## 地址与执行门槛

- 本轮宿主低址 `[0x015da000,0x015e4200)`，头部采用 D2 的 `0xc15da000`，宿主可写状态按 D2 的 +0x40000000 别名访问。数组 `[0x415dfe20,0x415e3e20)`；按该映射，逻辑入口 **落在宿主数组的低址投影内**。RX 实际重建到数组起始处，RW 到 +0x1000；不是按链接地址写入。模型的 0x015e6000 栈页也没有实机所有权证明。任务栈沿用 D2 的 8 KiB，未量测最坏余量。
- ARM926 分离 D/I；写缓冲排空并非 D-cache 清理。未来先证明独占且与宿主、OEM、栈、DMA 均不重叠的物理区间，核实页表、FCSE、取指权限和所有别名缓存属性，再验证旧脏别名处理、写后 D 清理及写缓冲排空、对应 I 行和预取失效的处理器适用顺序与重复装载证据。本包不操作 CP15。Unicorn 改 RX 权限不是硬件同步证据。
- [B619](../../src/b619_entry.S) 切栈后调用的是预装 `main`。未来还需在独立槽证明入口仅命中一次、前后 SP、r4–r11、返回 PC、CPSR 控制位一致、双端哨兵和栈界有效、BSS/初值及返回值正确、全程有界且 OEM 继续工作。单次日志或响声不证明这些条件。

## 仅供后续隔离装载验收

1. 仅限既有 D2 环境的 3.2-f2、已备份的专用 FAT32 卡。保留 LC2RSV.BIN 原位置和内容。备份旧模块和旧报告，移走旧 LCDFAT.BIN 防误判。核对本轮摘要后将配对文件置根目录，不叠加其他实验。断 USB、关无线，关机插卡，取景稳定后半按松开一次，静置至少 20 秒，确认写卡结束再正常关机。异常、重启或缺报告即停，保留现场，不重触发。
2. **不是整卡零写入**：自研通道仅 CMD13/CMD17、FatFs 只读。沿用 [D2](../../src/lab2d_storage.c) 的恢复检查、GIVE 和调度恢复。未借到或已安全归还时，可能通过 POST → OEM SAVE 创建/覆盖根目录 `LCDFAT.BIN` 一次（512 B，含可报告的失败，可能伴随 FAT/目录更新）。恢复未确认则抑制；无 PRE、B619 日志、串口、USB 或自研块写。OEM 自身其他活动不在统计内。SAVE 返回值未作成功证明。
3. 取回新报告到主机，配合原输出目录解码（非原 D2 解码器）：

```powershell
python -B modules/elf_card/build.py out/elf-card/195af9cf C:/capture/LCDFAT.BIN
```

要求成对文件摘要、DFAT 校验和、tag、长度、CRC、word[32]=STG1、FAT32、两段及入口、成功读数和时限均通过，`staging_passed=True`；同时取景/按键持续正常、无卡错、能正常关机，离线复核 TEST 未变。仅证明本次装载任务与 OEM 共存的观测结果，不是 ELF 可返回验收。备份报告后移除测试对并恢复原卡文件。
