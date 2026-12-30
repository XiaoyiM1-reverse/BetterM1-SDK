# BetterM1::Health — 自研程序运行摘要

手动 `add_subdirectory(services/debug/health)` 并链接 `BetterM1::Health`，独立于 Debug 服务。关闭时只保留本目录的 `include` 搜索路径，两个宏均不求值；用 `#if BM_HEALTH_ENABLED` 裁剪上下文和读取代码。手动编译需对库和使用者同时定义 `BM_HEALTH_ENABLED=1`。

```c
#include <services/health.h>
#if BM_HEALTH_ENABLED
static bm_health_t stats; /* initially zero */
#endif

/* At transitions in the application's own event loop: */
BM_HEALTH_SAMPLE(&stats, now_ticks(), 10, true);  /* work starts */
do_work();
BM_HEALTH_SAMPLE(&stats, now_ticks(), 20, false); /* idle starts */
```

- 每个上下文只对应一个时钟和一个栈。单线程独占，ISR 不并发访问；应用继续负责外设和看门狗。新窗口使用全零上下文。宏忽略返回值，需处理失败时直接调用同名小写函数。`samples` 达 `UINT32_MAX` 后新采样返回 false，保留原摘要。
- 32 位递增时基须连续且按序，任意相邻两次间隔 **小于** 2³² tick。通过无符号差值累计 `elapsed_ticks`，`wraps` 记录观察到的回绕次数；时钟重置或整圈遗漏不可辨。首点仅定基准，末点之后不计。至少两点时 `max_gap_ticks` 和 `max_from_id`、`max_to_id` 标出最早的最长间隔，包含空闲时间。每条独立心跳可另用一个上下文。
- `busy` 标注从该点到下一点的状态。`elapsed_ticks` 非零时，以 `busy_ticks / elapsed_ticks` 的实数比值估计忙碌占比；非硬件 CPU 计数，未标记中断等时间归入当时阶段。原始计数可在主机换算，避免端上浮点及整数乘法溢出。
- `BM_HEALTH_STACK(&stats, low, bytes, paint)` 只读调用方自有、已停用且向低地址增长的栈。启用该栈之前由调用方预填固定字节，检查时始终传入同一范围和填充值，排除保护区，且不得与上下文重叠。传入错误地址或虚报长度无法由 C 校验。库不获取 SP、不写栈、不保留指针。从低地址连续填充值估算剩余量，`stack_bytes - peak_used_bytes` 表示历史最小估算余量；跳过写入或恰好同值会低估使用量，不用于判定栈溢出。空指针、零长度、容量改变均返回 false。

在本目录运行主机验证：

```sh
cmake -S . -B build-host -DBUILD_TESTING=ON
cmake --build build-host --config Release
ctest --test-dir build-host -C Release --output-on-failure
```

GNU Arm 15.2.1、ARM926EJ-S、Release `-Os`：对象 text 300 B，data/bss 0，单上下文 56 B，无未解析符号，无堆分配。采样 O(1)，栈检查最坏 O(bytes)，安排在非实时阶段。未上板测量延迟和功耗。
