# coexist04：固定样本独立链接，仅主机模拟

在 Labs 根目录运行 `python -B modules/coexist04/check.py`。实测 GNU Arm Embedded 15.2.1（gcc、nm）、Python + Unicorn 2.1.4。依赖同级 BetterM1-SDK、YILoader，已有 Labs `out/single03/{single03.elf,M1PLUS.BIN}` 与 YILoader `out/p1a-rc/experiments/{hello,timer}.elf`。代码内锁定四个 SHA256，RC1 与 YILink `src/yilink/images.py` 一致；不同构建即停止。仅在此目录短暂生成链接脚本和 ELF；无文件选择、下载、设备访问及镜像输出。

## 实际布局与冲突

据 single03 的 `single.ld`、`host.c`、`fixed.S`、SDK `startup/returnable.ld` 和实测 ELF32 PT_LOAD、nm。以下为物理半开区间；仅在此窗口折叠低地址、+0x40000000、+0xc0000000。single03 RW 的 p_paddr 为低地址，RC1 RW 则同高位 VMA，直接按 p_paddr 判交会漏报。按 memsz 而非 filesz 判交。

| single03 | 物理范围 | 字节 |
|---|---|---:|
| PLUS 头 | 015da000–015da020 | 32 |
| 宿主 RX | 015da020–015da1a0 | 384 |
| 宿主 RW，含 32 B 状态及对齐、8192 B 任务栈 | 015da1a0–015dc1c0 | 8224 |
| 宿主空隙 | 015dc1c0–015e3fe0 | 32288 |
| 前保护 | 015e3fe0–015e4000 | 32 |
| DBG2 RX | 015e4000–015ebff0 | 32752 |
| RX 余量 | 015ebff0–015ee000 | 8208 |
| DBG2 RW，448 data + 14784 BSS | 015ee000–015f1b80 | 15232 |
| RW 余量 | 015f1b80–015f1fe0 | 1120 |
| 栈保护 | 015f1fe0–015f2000 | 32 |
| DBG2 栈 | 015f2000–015f4000 | 8192 |
| 尾保护 | 015f4000–015f4020 | 32 |

首个 PT_LOAD 从 015d9f2c 起的 628 B 包含 244 B ELF 头表；single03 `build.py` 用 objcopy 提取节后加 PLUS 头，实际未复制这 244 B。YL02 数据槽 `slots` 在 415ee384，8192 B 已计入 BSS，并非空闲执行区。OEM 调用栈另在窗口外，容量未知。

HELLO/TIMER 原样分别与 DBG2 的 RX 起始重叠 60/52 B、RW 起始重叠 8 B（4 data + 4 BSS），还共用整个栈保护和栈；两样本彼此同样重叠 52 + 8 + 32 + 8192 B。保留前/尾保护也解决不了这一点。启动代码靠调用者提供 SP，`run_fixed` 已用同一栈顶；仅移动代码会留下原 RW 绝对地址。

## 候选分配与验收

仅模拟假设：PLUS 校验完成后允许复用宿主零填充。两个 12288 B 窗口分别从 015dd000、015e0000 起，余量分为前 3648 B、后 4064 B。相对偏移 0000–0020 前保护，0020–0800 RX（2016 B），0800–0fe0 RW（2016 B），0fe0–1000 栈保护，1000–3000 栈（8192 B）。只用 SDK 脚本的临时副本改变 MEMORY 和栈顶，分别编译 `p1a_basic` 固定源码，保持 SDK ARM 启动与 TIMER 计算。入口 015dd020/015e0020，RW 415dd800/415e0800，SP 415e0000/415e3000。除两个 RW 地址字面量外，链接结果 RX、data 逐字节等于固定 RC1；BSS 和符号另验。

同一 Unicorn ARM926 内存用共享后备映射三个别名，先复制原始 PLUS 作背景，确认空隙为零；只在模拟副本中填充候选，每次恢复 data、清 BSS，两轮交替返回 42、3、42、3。检查读写范围、PC、SP、返回地址、整片 RAM 非预期变化，观察两者各用栈 8 B。未启动宿主、不模拟并发、缓存、DMA、IRQ、OEM 所有权或功耗；8 B 不代表最坏值。填空隙会改变内存中的 PLUS 校验，现有宿主未集成这些样本，亦无实机放行结论。
