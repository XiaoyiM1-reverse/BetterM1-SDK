# RAM Trace · 事件记录接口

**用途。** [Trace](../services/trace/README.md) 是进程内固定长度的事件历史。`BetterM1::Trace` 只需 C11 支持，不注册中断、不访问寄存器、不获取时钟，也不依赖 USB、RTOS、文件系统和日志格式化组件。应用负责提供事件字典、时间单位与导出通道。

## 布局与容量

[`bm_trace_event_t`](../services/trace/include/betterm1/trace.h) 为 12 字节。表内偏移为目标机内存布局，不定义跨设备序列化协议。

| 字节偏移 | 字段 | 类型 | 约定 |
|---:|---|---|---|
| 0 | `timestamp` | `uint32_t` | 调用方采样；零有效，回绕不改变存入顺序 |
| 4 | `event` | `uint16_t` | 调用方定义的事件编号，零有效 |
| 6 | `flags` | `uint16_t` | bit 0 为 `BM_TRACE_ERROR`，bit 1–15 由调用方定义 |
| 8 | `value` | `uint32_t` | 原样保存的数值，例如错误码、阶段或计数 |

`bm_trace_t` 由调用方静态分配。ARM EABI 下单实例共 1560 B：128 × 12 B 滚动记录、12 B 独立首错、12 B 索引和计数。库无全局记录区。单次读写和逻辑复位均为 O(1)；写满后覆盖最旧项，不等待消费者。覆盖次数饱和于 `UINT32_MAX`，不是硬件事件丢失计数。

## 调用约束

```c
#include <betterm1/trace.h>
static bm_trace_t trace;

void record_fault(uint32_t tick, uint16_t event, uint32_t reason)
{
    bm_trace_record(&trace, tick, event, BM_TRACE_ERROR, reason);
}
```

| 调用 | 结果 |
|---|---|
| `bm_trace_init(t)` | 清除可见历史、首错和覆盖计数。静态零初始化等价于初始空状态。未初始化的自动对象必须先调用此函数。 |
| `bm_trace_record(t, timestamp, event, flags, value)` | 写入一条事件；第一次置 bit 0 时同时固定一份独立副本。后续覆盖和错误不替换它。 |
| `bm_trace_count(t)` | 当前有效条数，范围 0–128。 |
| `bm_trace_overwritten(t)` | 自初始化以来因容量不足而覆盖的条数。 |
| `bm_trace_at(t, index)` | 从旧到新，0 为最旧；越界返回 `NULL`。 |
| `bm_trace_first_error(t)` | 首个错误的副本指针，无错误返回 `NULL`；若原条目仍在环中，两处均可见。 |

`t` 为 `NULL` 时写入和初始化无操作，计数返回零，查询返回空指针。返回的只读指针借用实例存储，须在下次写入或初始化前复制。所有写、读、导出、复位必须串行化；不支持中断与前台同时访问同一实例。建议按执行上下文分别记录，先快照有效事件再在临界区外导出。不得将未使用槽或整个实例直接作为报告发送：初始化不会清除旧槽内容。RAM 记录不承诺复位或断电保持，不证明日志成功导出。
