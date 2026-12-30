# BetterM1::Debug — 协作式检查点

仅用于自研程序主动标记的执行阶段，不接管 CPU、异常或外设。CMake 单独 `add_subdirectory(services/debug)` 后链接 `BetterM1::Debug` 即启用；若 SDK 已添加此目录则直接链接。手动编译时为库与使用者同时定义 `BM_DEBUG_ENABLED=1`。关闭时只保留 `include` 搜索路径，移除链接和定义；四个标记宏不求值、不引用上下文。调度代码需自行用 `#if BM_DEBUG_ENABLED` 裁剪，勿把业务副作用放在宏参数中。

```c
#include <services/debug.h>

/* main loop owns d, pc and value. Call once per fresh session. */
static bm_debug_t d;
static unsigned pc;
static void start(uint32_t session, uint32_t now_ms) {
    pc = 0;
    bm_debug_init(&d, session, now_ms, 30000);
}

static void tick(uint32_t now_ms, bool connected, uint32_t value) {
    bm_debug_poll(&d, now_ms, connected);
    /* Dispatch validated commands here via bm_debug_command. */
    if (d.state != BM_DEBUG_RUN) return;
    switch (pc++) {
    case 0: BM_WATCH_U32(&d, "value", value); BM_BREAK(&d, 1); break;
    case 1: BM_BREAK_IF(&d, 2, value == 0); break;
    case 2: BM_CHECKPOINT(&d, 3); break;
    default: bm_debug_finish(&d); break;
    }
}
```

每次仅执行一个阶段。宏只更新状态，**不会中断后续 C 语句**。每个检查点后主动交回主循环，等待和暂停时仍由应用服务 USB、计时器和看门狗。单线程调用，ISR 只排队，不与主循环共享可变上下文。传入有效上下文，观察名称用静态字符串；保留最近一次观察值及最近标记的源位置。启动点编号 0 留给 WAIT。

- 初始 WAIT 在线上报告为暂停（2），`hit=1`。F5 运行到下一个强制断点或条件为真的断点；F10 在下一处标记暂停，条件为假也算一个检查点。观察值更新不消耗步进。每次进入 PAUSED 或 DONE，`hit` 加一；耗尽时关闭会话并报告 TIMEOUT，避免编号复用。
- 传输层校验帧、长度及 build，使用每次启动都不同的非零 session，然后调用 `bm_debug_command(&d, session, hit, cmd)`。只有匹配当前会话和编号的 WAIT/PAUSED 接受继续、步进或结束；DONE 只接受结束。运行时拒收控制，旧命令无效。`false` 表示未执行。应用把 DONE 转为完成提示并保留 5 秒供轮询，ENDED/TIMEOUT 则交给应用清理退出。
- 每轮先 poll 再处理命令；`connected` 应反映实际会话存活，而非仅设备供电。初始未连接从 init 计时；后续断线从首次离线 poll 计时。到达超时时间后重连也不恢复。用单调毫秒计数，允许 uint32 回绕，超时与最长轮询间隔之和须小于一次回绕周期。零会话或零超时视为配置错误，直接进入 TIMEOUT。

本目录可独立用 CMake + CTest 运行主机测试。GNU Arm 15.2.1、ARM926EJ-S、Release `-Os` 下库对象 text 493 B、data/bss 0，每个上下文 48 B，另计调用点及名称字符串。无堆分配、无忙等、无未解析符号；未实测功耗和硬件时序。
