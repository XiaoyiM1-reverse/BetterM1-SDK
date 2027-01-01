# ARM926EJ-S · 处理器规格

以下为 Arm 公版规格及 SDK 调用约定。SoC 修订、片上外设和板级映射需另行确认。

## 1　处理器参数

| 参数 | 值 | 依据与限制 |
|---|---|---|
| 指令集 | ARMv5TEJ | 32 位 ARM、16 位 Thumb 指令编码，含增强 DSP 指令及 Jazelle 扩展 |
| 执行流水线 | 5 级 | 取指、译码、执行、访存、写回；ARM 状态下普通操作数读取 PC 通常为当前指令地址 + 8，不是异常 LR |
| 通用寄存器 | R0–R15，32 位 | R13 SP、R14 LR、R15 PC；部分寄存器按模式分组 |
| 处理器模式 | USR、SYS、SVC、IRQ、FIQ、ABT、UND | [CPSR 位定义](M1_CPU.md#21-cpsr--当前程序状态寄存器) |
| 调用约定 | AAPCS32，软浮点，公共接口 SP 对齐 8 B | 工程 ABI，不是芯片复位值 |
| 指令与数据缓存 | 分离，VIVT，4 路，行长 32 B | DDI 0198E；板上容量、锁定区与使能状态未确认 |
| 存储管理 | CP15、MMU、写缓冲 | 入口映射、FCSE PID、页表归属及缓存状态须由平台描述 |
| CPU 时钟 | 未确认 | 不由指令数量推算运行秒数 |

### 1.1　模式与寄存器组（内核）

| CPSR.M | 模式 | 分组寄存器 | SPSR |
|---|---|---|---|
| `0x10` / `0x1F` | USR / SYS | 两者共享 R0–R14；USR 非特权，SYS 特权 | 无 |
| `0x11` | FIQ | 独立 R8–R14 | SPSR_fiq |
| `0x12` / `0x13` | IRQ / SVC | 各自独立 R13、R14 | SPSR_irq / SPSR_svc |
| `0x17` / `0x1B` | ABT / UND | 各自独立 R13、R14；两类 Abort 共用 ABT 组 | SPSR_abt / SPSR_und |

模式切换不复制栈内容。初始化 `SP_svc` 不会初始化其他异常栈。CPSR 的 `N/Z/C/V` 为条件标志，`Q` 为累积饱和标志，`J/T` 指示执行状态；`I/F` 为 IRQ/FIQ 屏蔽位，不是挂起位。

### 1.2　异常向量

CP15 控制寄存器 `c1.V` 为 0 时向量基址为 `0x00000000`，为 1 时为 `0xFFFF0000`。每槽 4 B，放置 **ARM 指令**，不是初始 SP 或函数指针。下表 `A` 为触发异常的 ARM 指令地址，`N` 为中断返回应继续执行的地址；LR 关系限于真实 ARM 状态异常入口。

| 槽号 | 偏移 | 来源 | 入口模式 | 分组 LR |
|---:|---|---|---|---|
| 0 | `0x00` | Reset | SVC | 不作返回依据 |
| 1 | `0x04` | 未定义指令 | UND | `A + 4` |
| 2 | `0x08` | SWI / SVC | SVC | `A + 4` |
| 3 | `0x0C` | 预取中止 | ABT | `A + 4` |
| 4 | `0x10` | 数据中止 | ABT | 精确中止时 `A + 8` |
| 5 | `0x14` | 保留 | — | — |
| 6 | `0x18` | IRQ | IRQ | `N + 4` |
| 7 | `0x1C` | FIQ | FIQ | `N + 4` |

真实非复位异常将原 CPSR 保存到目标模式 SPSR，切换到 ARM 状态并置 I；FIQ 还置 F。复位时 I、F 均置位。直接跳到向量槽只执行指令，不触发硬件保存动作。异步写缓冲错误的 LR 未必能定位原写指令；同模式再入还会覆盖前次 LR/SPSR。

## 2　MMU 与 Cache（内核）

CP15 是特权协处理器接口，不是 MMIO。下表按功能列出寄存器组，非完整读写编码。

| CP15 | 字段或功能 | 交接时须区分的状态 |
|---|---|---|
| `c0` | 主 ID、Cache Type | 处理器修订与缓存配置分开识别；均非 SoC 批次号 |
| `c1` | `M[0]`、`A[1]`、`C[2]`、`B[7]`、`I[12]`、`V[13]` | 依次为 MMU、对齐检查、数据缓存、大端选择、指令缓存、高向量；此处 B 不同于页表 B 位 |
| `c2` / `c3` | 一级转换表基址 / 域访问控制 | 一级表占 16 KiB，按 16 KiB 对齐；16 个域各占 2 位，Client 检查 AP，Manager 跳过 AP 检查 |
| `c5` / `c6` | 故障状态 / 故障地址 | 按中止类型与有效性解释 |
| `c7` / `c8` | Cache 与写缓冲操作 / TLB 维护 | 页表更新、旧翻译失效和取指同步是不同操作 |
| `c13` | FCSE PID `[31:25]` | MMU 开启时低 32 MiB 的 VA 加上 `PID << 25` 得 MVA；其他 VA 不变 |

MMU 开启时，TLB 缓存地址翻译；未命中时按 MVA 查一级表。段描述符映射 1 MiB，二级表可映射 64 KiB 大页、4 KiB 小页，细页表还支持 1 KiB 微页。访问需结合域、权限和描述符 `C/B` 属性判断。ELF 的 `PF_R/W/X` 是装载权限标志，不会自动生成页表或硬件防执行属性。

VIVT 缓存按虚拟地址索引和标记。同一物理位置经不同 MVA 访问时可能存在多个副本。写入代码后须区分 D-cache 脏行写回、CPU 写缓冲排空、外部同步、I-cache 失效及预取同步。`volatile` 与 I/F 屏蔽均不能替代上述动作。地址别名、整行所有权和 DMA 交接见[缓存与地址别名](ARM926_CACHE.md)。

## 3　参考资料

- Arm [ARM926EJ-S Technical Reference Manual, DDI 0198E](https://developer.arm.com/documentation/ddi0198/e/)：程序员模型、MMU、缓存与写缓冲、TCM、指令存储同步。
- Arm [ARM Architecture Reference Manual, DDI 0100](https://developer.arm.com/documentation/ddi0100/latest/)：ARMv5 异常入口、程序状态与分组寄存器；[AAPCS32](https://github.com/ARM-software/abi-aa/blob/main/aapcs32/aapcs32.rst)：公共接口栈对齐。
