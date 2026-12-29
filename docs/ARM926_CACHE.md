# ARM926EJ-S 缓存与 DMA 交接规格

适用范围：BetterM1 的 ELF 装载交接与 USB 设备端 DMA 移植。**ARM** 表示公版内核规格；**模型**表示 SDK 离线行为；**待确认**表示板级准入项。本文不是 M1 页表、USB 寄存器或实际总线地址规格；未确认条件时不启用真实交接。本文不改变 CPU、MMU、外设或现有 SDK 构建。

## 1　内核接口（ARM）

ARM DDI 0198E（r0p5）规定独立 I/D cache，均为 VIVT（虚拟索引、虚拟标签）、4 路、每行 8 字即 **32 B**；D-cache 可按映射属性采用 write-back 或 write-through。M1 的内核修订、缓存容量、启用状态、页表 `C/B`、访问权限与 lockdown 状态须独立确认；不从型号推定。参考 [A1]、[A2]。

下列为 ARM 特权态的 CP15 编码，均为 `MCR p15, 0, Rd, c7, CRm, op2`。按行操作的 `Rd` 是该行的 **MVA**，低 5 位清零；SBZ 项传零。执行后端须约束编译器的内存重排，不能用 `volatile` 指针替代缓存和总线操作。[A1]

| 操作 | `CRm, op2` | `Rd` | 效果 |
| --- | --- | --- | --- |
| D clean 行 | `c10, 1` | MVA | 脏行写回，行仍有效 |
| D invalidate 行 | `c6, 1` | MVA | 丢弃该行，含脏数据；不写回 |
| D clean+invalidate 行 | `c14, 1` | MVA | 脏行写回，再失效 |
| CPU write-buffer drain | `c10, 4` | SBZ | 等待此前 CPU 写缓冲排空；不清 D-cache，不等待 DMA |
| I invalidate 行 | `c5, 1` | MVA | 对应取指映射的行失效 |
| I invalidate 全部 | `c5, 0` | SBZ | 全 I-cache 失效；不代替 D clean 或预取同步 |

不以全 D invalidate 作为范围失败的回退，避免丢弃宿主脏数据。预取同步是独立步骤：TRM 指出非顺序取指丢弃预取缓冲，例如显式分支；非缓存自修改的“写后只分支”例仅限该节给定条件。缓存代码仍须执行第 3 节完整 IMB。本文不把 ARMv7 `DSB/ISB` 或不在 [A1] 表 2.18 中的 `c7,c5,4` 当作 ARM926 后端契约。[A3]、[A4]

## 2　地址与完整缓存行（模型 + 准入）

| SDK CPU 窗口（半开） | 视图 | 规范偏移 P |
| --- | --- | --- |
| `[0x00000000, 0x10000000)` | 低地址，只读/取指 | `VA` |
| `[0x40000000, 0x60000000)` | 高地址非缓存数据 | `VA - 0x40000000` |
| `[0xC0000000, 0xE0000000)` | 高地址缓存 | `VA - 0xC0000000` |

1. `m1_mem_normalize()` 的 P 只用于规范区间比较；`P >= 0x10000000` 无低别名。`m1_mem_cached()` / `m1_mem_uncached()` 只做视图换算。**CPU VA、CP15 MVA、规范偏移 P、平台 PA、设备总线地址是不同对象**；禁止从窗口算术推出 PA 或 USB 总线地址。PLUS `[0x015DA000, 0x016D7000)` 只是模型中的区间，不代表空闲或授权。[S1]
2. CP15 按行维护使用产生该行的 MVA，不能以“同 P”的另一 VA 代替。MMU 开启时，`VA < 0x02000000` 的 FCSE 转换为 `VA + (PID << 25)`；PID 为 0 时不变。MMU 关闭时不做 FCSE 转换。按条目维护的操作数不会再自动做 FCSE；必须使用产生该缓存条目的上下文，不能用当前 PID 覆盖历史别名信息。[A2]
3. 对非空 `[base, base + len)`，用宽整数计算终点和行范围；要求字节终点 `<= 2^32`，覆盖所有与字节区间相交的 32 B 行。首行为 `base & ~31`，末行为 `(end - 1) & ~31`，循环在末行停止、禁止递增回绕；空区间不做维护。VA/MVA 边界、属性变化、FCSE 窗口和别名边界须拆分或拒绝，禁止把不连续的 MVA 当连续范围。任何舍入扩展须仍在已知映射和独占授权内。
4. 先把目标、保留区和候选槽按 P 对比，再检查舍入后的整行。拒绝与加载器自身代码/栈/数据、向量、宿主保留区、其他活跃镜像及 USB DMA 槽冲突。相邻同属一个静止镜像的段可共用整行；不同所有者不得共行。不存在“后写者优先”的别名一致性：整个时段只有一个写视图，其他缓存副本由交接协议排除或显式维护；未知别名即不交接。[A2]、[S1]

## 3　ELF CPU 写入 → 取指（未来板级加载器）

现有 `yi_elf_load()` 只写隔离模拟 RAM。它以规范地址验证 `p_vaddr/p_paddr` 的一致范围，按 `p_filesz` 复制并清零到 `p_memsz`；失败可能留下部分镜像，不执行入口。`plan.entry` 保留 ARM/Thumb 位，`plan.entry_address` 是去状态位的规范地址；后者既不是跳转目标也不是 CP15 MVA。[S2]

| 阶段 | 规范动作与准入条件 |
| --- | --- |
| E0 验证／冻结 | 预检全部非空段及其舍入行、入口、保留区和所有权。记录实际写映射与准许执行的映射，核实当前及接收方 MMU/FCSE、权限和属性。禁止宿主/IRQ/FIQ/DMA 访问，在独立稳定的代码和栈上执行加载与切换。不把关闭 IRQ 当成 DMA 停止证明。 |
| E1 处理旧 D 别名 | 如切换写视图，或任何非写视图可能留有旧 D 行，写入**前**在该行原 MVA clean+invalidate，再 drain；交接期间禁止重新填入这些别名。典型情况：改走 `0x400…` 写入之前，先清理并失效 `0xC00…` 的旧 D 行。新数据通过非缓存视图写入后不得再 clean 可能含旧脏数据的缓存别名；否则旧写回可覆盖新内容。 |
| E2 完成写入 | 复制每个 `PT_LOAD` 的文件数据并清零尾部，覆盖整个 `p_memsz`；若有其他经验证的改写，也须在同步前完成。失败一律撤销进入资格，不跳转。 |
| E3 D clean | 按实际**缓存写**映射的 MVA clean 所有写入的行，含非执行段和 BSS；确认非缓存写且已满足 E1 时，跳过该写映射的 D clean，不跳过后续 drain。 |
| E4 drain | E3 全部结束后排空 CPU 写缓冲。已证实非缓冲的映射可以降低操作需求；本文基线仍保留 drain。 |
| E5 外部同步 | 如 I/D AHB 路径、外层缓存或存储控制器要求，调用经平台验证且可等待完成的同步，使写入对指令侧可见；仅在证明不需该操作时略过。TRM 提到用非缓冲写或非缓存读触发外部同步，并未指定 M1 的地址或动作。 |
| E6 I invalidate | 以**取指**映射 MVA 逐行失效所有受写入影响的可执行范围，覆盖准许的所有可缓存取指别名（例如与写视图不同的低地址）。全 I invalidate 只可作为已授权的方案，不用于绕过未知映射和所有权。已证明整个受影响取指范围均不缓存时，可略过 I invalidate。 |
| E7 预取同步／发布 | E6 后，执行由板端后端确认的非顺序取指（例如转移到已同步的入口），不让旧的顺序预取继续执行。使用验证过的原执行 VA 和 ARM/Thumb 状态（如 `BX`），不得由 P 构造。CPU 交接所需模式、栈、异常向量、IRQ/FIQ 与返回契约由加载器另外建立。 |

序列按 TRM IMB 的 D clean → drain → 外部同步 → I invalidate → 预取同步。E0–E2 处理 SDK 地址与所有权；若交接包含 MMU/页表/FCSE 变更，另需明确的 MMU/TLB 与上下文切换流程，本序列不替代它。[A3]、[S2]、[S3]

## 4　USB 设备端 DMA（未来板级 DCD）

DMA 方向以 USB 设备端命名：**IN = DMA 从 RAM 读、发给主机；OUT = DMA 写 RAM、接收主机数据**。启用前确认控制器/IP、时钟/PHY/IRQ 及宿主交接、DMA 地址位宽与可达窗口、整个槽的对齐和长度约束、MMIO 有序映射、外层一致性、完成写入可见性和停止语义。先取得排他所有权并阻止原控制方提交；USB 完成不由 SD DMA1 状态推导。[S4]

| 阶段 | IN | OUT |
| --- | --- | --- |
| 交接前 | 填写独占槽，D clean 涵盖的整行，drain，执行所需平台发布顺序，再写地址/长度并提交 START。 | 对独占槽做 D clean+invalidate，随后 drain；若后端拆成两阶段，应 clean → drain → invalidate。执行平台发布顺序再提交 START，避免旧脏行随后覆盖 DMA 数据。 |
| DMA 所有 | CPU、ISR 和别名均不读写该槽；映射有效；不复用。 | 同左，即使短包或零长度，仍遵守所选槽与当前传输的所有权。 |
| 确认完成 | 由控制器契约证明该次 DMA 已完成且不再读槽，方可回收；一般无需 D invalidate。 | 由控制器/互连契约证明该次 DMA 停止写且数据已对 CPU 可见；按平台要求对完成事件做有序获取，D invalidate **整槽**，再读或复制实际有效字节。后置禁止 clean 或 clean+invalidate。 |
| 取消／超时／错误 | 不以超时、复位事件、IRQ 屏蔽或单独的 START 位作真实静默证明；未确认停止时隔离槽、保留映射。 | 停止且写入已静默后仍做后置 invalidate，丢弃包；之前禁止复用、解映射或读取。 |

非缓存槽仅在已去除旧 D 别名、整个生命周期不再有缓存访问且平台属性/写缓冲顺序已验证时可省略 D 行操作，不能省掉设备/CPU 交接顺序和完成判据。禁止对其他对象共享的部分行做破坏性失效；使用对齐独占的 bounce buffer。若实际控制器另有描述符，它们需要独立的映射、独占行和按生产者/消费者方向维护，不随数据槽自动同步。

现有 USB **模型**使用 5 个 64 B 独占对齐槽（每槽 2 行，另有最多 31 B 的对齐填充）；`map` 校验整槽地址、`prepare` 位于写入 START 前、`invalidate` 位于 OUT 的用户缓冲复制前。模型用 tag、START、DONE 和 `stop()` 验证状态；它们不是 M1 寄存器证据。ZLP 即使包长为 0，模型仍 map/prepare 整个 64 B 槽；这与通用零字节区间无操作不矛盾。回调所处上下文可能是 ISR，后端需串行化并提供有界的非阻塞交接设计；未知真实延迟时，不把不定等待塞入 ISR。[S4]、[S5]

## 5　验证与证据

| 证据编号 | 来源与定位 |
| --- | --- |
| A1 | Arm DDI 0198E r0p5，[CP15 c7](https://documentation-service.arm.com/documentation/ddi0198/e/programmer-s-model/register-descriptions/cache-operations-register-c7)，表 2.17、2.18 / 图 2.9。 |
| A2 | 同手册，[地址域](https://documentation-service.arm.com/documentation/ddi0198/e/programmer-s-model/summary-of-arm926ej-s-system-control-coprocessor--cp15--registers/addresses-in-an-arm926ej-s-system)、[c13 FCSE PID](https://documentation-service.arm.com/documentation/ddi0198/e/programmer-s-model/register-descriptions/process-id-register-c13)、[缓存结构](https://documentation-service.arm.com/documentation/ddi0198/e/caches-and-write-buffer/about-the-caches-and-write-buffer)。 |
| A3 | 同手册，[IMB 步骤](https://documentation-service.arm.com/documentation/ddi0198/e/instruction-memory-barrier/imb-operation)及[例程](https://documentation-service.arm.com/documentation/ddi0198/e/instruction-memory-barrier/example-imb-sequences)。例程标为步骤 1–4；不得把省略的预取同步当成可选。 |
| A4 | 同手册，[非缓存取指与 self-modifying code](https://documentation-service.arm.com/documentation/ddi0198/e/noncacheable-instruction-fetches/about-noncacheable-instruction-fetches/self-modifying-code)，非顺序取指时清预取。 |
| S1 | SDK [内存模型](../bsp/memory/README.md)，地址契约、布局与所有权。 |
| S2 | SDK [ELF 隔离装载](../middleware/elf/README.md)及 [ELF 计划结构](../middleware/elf/elf_loader.h)，范围、BSS、入口和失败语义。 |
| S3 | SDK [CPU 规格](M1_CPU.md)及 [CPU 头](../core/include/core/m1_cpu.h)，现有 drain 的作用边界。 |
| S4 | SDK [USB 板级移植要求](USB_DCD.md)及 [DMA1 范围](M1_DMA.md)。 |
| S5 | SDK [USB 模型头](../bsp/usb/include/bsp/m1_usb.h)及 [USB 模型实现](../bsp/usb/src/m1_usb.c)中的 `start_packet()`、`packet_event()` 和 `stop()`。 |

静态验收：核对 ARM 编码、编译器顺序、映射/别名、完整区间与控制器迁移条件。离线验收：仅检查[回调契约用例](../bsp/cache/)的顺序与范围；无 CP15、MMIO 或真实 DMA。板级验收尚未执行：在有独占授权的专用 RAM 记录内核/页表/FCSE 状态，比较冷热缓存的跨行 ELF/BSS 和 ARM/Thumb 入口；验证旧别名切换、USB IN/OUT 的短包、ZLP、取消、错误后无迟到写；保留完整行哨兵与 MMIO/DMA 轨迹。板级条件和结果未齐全前不启用后端。
