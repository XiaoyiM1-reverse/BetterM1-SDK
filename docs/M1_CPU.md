# CPU · 程序状态与写缓冲器

## 1 功能与适用条件

公共头文件：[core/m1_cpu.h](../core/include/core/m1_cpu.h)。目标代码采用 GCC `-mcpu=arm926ej-s -marm`，指令集 ARMv5TEJ。`M1_CPU_HAS_ARM_ACCESS=1` 表示已编译寄存器访问接口，不表示运行时具有特权。主机及 Thumb 构建仅提供字段解码。

指令依据：Arm《ARM Architecture Reference Manual》DDI 0100（PSR、MRS/MSR）及《ARM926EJ-S Technical Reference Manual》DDI 0198（CP15 Register 7）。此处描述目标架构，不据此认定板上内核修订号。

## 2 寄存器描述

### 2.1 CPSR — 当前程序状态寄存器

32 位内核寄存器，无 MMIO 地址。读指令 `MRS Rd, CPSR`；写指令 `MSR CPSR_c, Rm`，要求特权模式。下表访问属性为 SDK 的使用约定。应用入口继承上级状态，不假设复位值。

| 位 | 名称 | 访问 | 功能 |
|---|---|---|---|
| 31:8 | 高位域 | 保持 | 包括条件码；本接口不修改 |
| 7 | I | R/W | 1 屏蔽 IRQ，0 允许响应 |
| 6 | F | R/W | 1 屏蔽 FIQ，0 允许响应 |
| 5 | T | 保持 | 0 ARM，1 Thumb（J=0 时） |
| 4:0 | M | R | `10h` USR、`11h` FIQ、`12h` IRQ、`13h` SVC、`17h` ABT、`1Bh` UND、`1Fh` SYS |

`m1_cpu_mode(cpsr)` 原样返回 M，保留编码不映射为合法模式。`m1_cpu_irq_mask(cpsr)` 返回 `cpsr & 0xC0`，1 表示屏蔽，不表示中断挂起。

### 2.2 CP15 c7 — 排空写缓冲器

| 操作 | 编码 | 输入 | 访问 |
|---|---|---|---|
| Drain write buffer | `MCR p15, 0, Rd, c7, c10, 4` | Rd = 0 | 特权，命令写 |

`m1_cpu_drain_write_buffer()` 排空 CPU 写缓冲器。该命令不清理 D-cache 脏行，不等待外设完成内部操作，也不确认 DMA 已经停止。

## 3 编程顺序

1. 通过 `uint32_t m1_cpu_read_cpsr(void)` 取得当前状态快照。只在已建立特权 ARM 执行环境后进入以下临界区。
2. `uint32_t m1_cpu_irq_save(void)` 返回原 I/F 掩码，置 I、F 为 1。临界区从写入 CPSR 后开始，读写 CPSR 之间仍可能发生异常。
3. 完成短时共享状态更新。若设备协议要求排空写缓冲器，显式调用排空命令。
4. `void m1_cpu_irq_restore(uint32_t saved)` 以当前 CPSR 为基准，仅恢复保存的 I/F。嵌套调用按后进先出顺序配对，禁止跨任务、模式或异常返回复用掩码。

```c
#include "core/m1_cpu.h"

#if M1_CPU_HAS_ARM_ACCESS
static inline void count_event(volatile uint32_t *count)
{
    uint32_t saved = m1_cpu_irq_save();
    ++*count;
    m1_cpu_irq_restore(saved);
}
#endif
```

本例仅适用于同一 CPU 与其中断处理程序共享的 RAM 计数器。汇编 `memory` 约束限制编译器跨边界移动内存访问，不代替硬件同步。屏蔽期间不可等待需要 IRQ/FIQ 才能完成的事件；恢复后可能立即进入中断。

## 4 验证范围

[主机测试](../tests/test_cpu.c) 覆盖全部 256 种低八位组合，使用退出码而非 `assert`。ARM 交叉汇编核验指令生成；特权写入、异常时序与总线行为待实板验证。

## 5 板级中断控制器与等待指令

候选控制器基址 `0x22800000`。对普通源号 `n < 128`，组 `g=n>>5`、位 `b=n&31`。

| 字节偏移 | 暂定功能 | 已观察到的操作 | 复位值 |
|---|---|---|---|
| `0x04+4*g` | 中断状态 / 应答候选 | 读取；应答路径写 `~(1<<b)` | 未定 |
| `0x24+4*g` | 中断使能候选 | 读取及单比特读改写 | 未定 |

尚未确认硬件写零清除语义，不套用 SD Host STATUS 的 W1C 规则。见 [IRQ-01](M1_EVIDENCE.md#irq-01)。

源号 `0x2D`（SD Host）和 `0x35`（DMA1）在同一组但不是同一位；原厂另有条件注册源 `0x2B` 走另一 SD 事件路径，其物理来源仍待核实。非 SD 例子：计时窗口 `0x22810000` 的原厂处理程序由一个上层源进一步分派子事件。CPU 异常屏蔽、控制器应答、设备状态清除与软件回调完成是不同事件。

ARM926 的 WFI 是 CP15 等待指令，不是定时或应用退出接口。一个无返回分支的 WFI 循环即使被唤醒，也不会交还到宿主。板级唤醒条件未确认，见 [RST-02](M1_EVIDENCE.md#rst-02)。
