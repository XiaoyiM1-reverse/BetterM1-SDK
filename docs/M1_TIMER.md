# M1 Timer 外设参考手册

## 1　适用范围

本接口描述 32 位自由运行递增计数源的公共访问约定。它不声明计数器的 MMIO 基址、时钟频率、复位值或停止条件；这些属性必须由具体 SoC 参考手册或实测证据补充。SDK 只实现可移植的计数、回绕和轮询算法。

定义见 [`bsp/include/bsp/m1_timer.h`](../bsp/include/bsp/m1_timer.h)，实现见 [`bsp/timer/m1_timer.c`](../bsp/timer/m1_timer.c)。

## 2　计数模型

| 属性 | 约定 |
|---|---|
| 宽度 | 32 bit |
| 方向 | 递增 |
| 溢出 | 按无符号整数模 `2^32` 回绕 |
| 读取 | 由 `m1_timer_counter_fn` 回调提供 |
| 频率 | 由板级实现定义，本文不猜测 |

经过一次回绕的时间差使用 `now - start` 的无符号运算得到。调用者必须保证任一判断区间小于 `2^32` 个计数 tick；超出该区间无法从两个采样值唯一恢复真实经过时间。

## 3　接口

### `m1_timer_init`

绑定计数回调及其上下文。空对象或空回调返回 `M1_TIMER_INVALID`。

### `m1_timer_now`

读取当前计数值。未绑定对象返回 `0`，适用于错误路径；正常驱动应在初始化阶段检查返回值。

### `m1_timer_elapsed` / `m1_timer_expired`

采用无符号差值处理回绕。`m1_timer_expired(start, now, timeout)` 在差值大于等于预算时返回非零；`timeout=0` 表示立即满足。

### `m1_timer_wait`

按以下顺序循环：调用条件回调、计数样本加一、读取当前计数并检查时间预算。条件回调返回非零时返回 `M1_TIMER_OK`；时间预算耗尽返回 `M1_TIMER_TIMEOUT`；循环达到 `budget` 返回 `M1_TIMER_BUDGET`。`budget=0`、未绑定计数源或空条件回调返回 `M1_TIMER_INVALID`。

`timeout_ticks=0` 关闭时间限制，但仍受 `budget` 限制。`samples` 可为空；非空时返回实际条件采样次数。

## 4　访问属性与未决项

本模块没有直接寄存器访问。计数器地址、计数时钟源、低功耗行为、复位值、读清除/锁存语义及跨核可见性仍待确认。

## 5　验证

[`tests/test_timer.c`](../tests/test_timer.c) 使用内存回调验证：跨 `0xffffffff→0` 回绕、正常成功、时间超时、轮询预算耗尽和无效参数。测试不访问物理设备，也不调用原厂任务、延时或文件系统接口。
