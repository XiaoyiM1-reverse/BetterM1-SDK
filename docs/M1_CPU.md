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

### 3.1 选择性屏蔽与恢复

`m1_cpu_interrupt_state()` 返回 I/F 两位。`m1_cpu_irq_enabled()`、`m1_cpu_fiq_enabled()` 分别检查 I、F 是否为零。两次查询不是同一快照；同时判断两位时请读取一次状态。

`m1_irq_state_t m1_cpu_interrupt_save(m1_interrupt_mask_t mask)` 返回旧 I/F，新的 I/F 为 `旧值 | (mask & 0xC0)`。`m1_cpu_interrupt_restore(saved)` 仅恢复这两位。旧 `m1_cpu_irq_save()` 与 `M1_INTERRUPT_ALL` 等效。

| 参数 | 追加屏蔽 | SVC ARM 从 0x13 进入 | 从 0x53 进入 |
|---|---|---|---|
| `M1_INTERRUPT_IRQ` | I | 0x93 | 0xD3 |
| `M1_INTERRUPT_FIQ` | F | 0x53 | 0x53 |
| `M1_INTERRUPT_ALL` | I 和 F | 0xD3 | 0xD3 |

例如外层仅屏蔽 IRQ、内层联合屏蔽时，控制字按 `13 → 93 → D3 → 93 → 13`（十六进制）变化。每层独立保存掩码，所有错误退出先恢复再调用宿主服务。仅屏蔽一类异常时，另一类仍可抢占；外设 DMA 不受此操作约束。

离线复核：[ARM 指令测试](../tests/test_cpu_interrupt.py)。核对的是控制字，不验证外设实际路由、恢复后的待处理中断延迟或允许的最长窗口。

### 3.2 目标板验证范围

3.2-f2 托管、ARM SVC、初始控制字 `0x13`。未屏蔽、仅 F、仅 I、联合四种短窗口的控制字分别为 `0x13/53/93/D3`，退出均读回 `0x13`。通道 5 在窗口内推进 1200–1202 ticks。该组测量不覆盖嵌套恢复、实际中断送达或长时间屏蔽。参见 [中断路由](M1_INTERRUPT.md)。

双层嵌套另在相同托管环境验证。外层为 I 或 F 时，内层分别追加同类、异类或联合掩码；外层为 I/F 联合时，内层分别追加 I 或 F。八种组合均在内层退出后保持外层掩码，外层退出后回到 `0x13`。各项计时区间为 1200–1215 个通道 5 计数，非最大中断延迟保证。未覆盖任意深度嵌套或跨异常上下文恢复。

## 4 板级中断控制器与等待指令

候选控制器基址 `0x22800000`。对普通源号 `n < 128`，组 `g=n>>5`、位 `b=n&31`。

| 字节偏移 | 暂定功能 | 软件访问方式 | 复位值 |
|---|---|---|---|
| `0x04+4*g` | 中断状态 / 应答候选 | 读取；应答路径写 `~(1<<b)` | 未定 |
| `0x24+4*g` | 中断使能候选 | 读取及单比特读改写 | 未定 |

写零清除语义未定，不套用 SD Host STATUS 的 W1C 规则。板级特权写入行为、异常时序及总线行为未定。

源号 `0x2D`（SD Host）和 `0x35`（DMA1）分别对应组 1 的位 13 和位 21。源号 `0x2B` 按条件注册，用于另一类 SD 事件，物理来源未定。计时窗口 `0x22810000` 的多个子事件由同一上层中断源分派。CPU 异常屏蔽、控制器应答、设备状态清除与软件回调完成须分别判定。

ARM926 的 WFI 是 CP15 等待指令，不是定时或应用退出接口。无返回分支的 WFI 循环在唤醒后仍不向宿主交还控制权。板级唤醒条件未定。
