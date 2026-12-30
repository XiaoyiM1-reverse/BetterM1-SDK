# USB-RAM v1 · 3.2-f2 离线预验证候选

另有独立的 [恢复提示音子测验](RECOVERY.md)，位于 `recovery-tone/` 子目录，**无启动提示**。下文只描述原预验证版，两个同名镜像请按哈希区分。

**暂不上机，不是刷机包，也不是插拔实测包。** 镜像入口返回 OEM Worker，采样任务只留易失 RAM。唯一设计的可听信号是 Worker 接受 START 后再读模式为 0 时请求一次 OEM `0x14ebb4(2)`，依据 [B620](../../../workbench/firmware/yiloader/src/lab2_b620.c#L51)。它不证明首次采样、枚举、弹出、断开、恢复、任务结束或写卡成功；音量设置、调度或模式切换可能使其不可闻。检查和调用之间有竞态，模式不是互斥锁。无 USB 记录读出通道，无报告是设计行为，不因无报告重试。持久化空闲对照可单独沿用已验证的 [B620](../../../workbench/firmware/yiloader/docs/B620-OBSERVATION.md)，全程不接 USB；其 SD 访问不是本模块的一部分。

## 证据与边界

- 只读 [模式](../../../workbench/docs/boot04/usb_index.md#L19) `0xC146184C` 对齐 32 位及 [弹出候选](../../../workbench/docs/boot04/usb_eject_spec.md#L22) `0xC14CA470` 单字节，不扩大读取、不追指针。模式 4 仅是 MSC 候选；弹出字节可能早已置位，清除时机未知。两次模式值不等标记跨变化读，相等也不保证原子性。没有独立 VBUS 或枚举完成信号。
- 复用 [B611](../../../workbench/firmware/yiloader/src/lab2_b611.c#L392-L417) 入口、任务参数、时钟、等待与 ext_tsk 约定；入口只在 ARM SVC、未初始化、模式 0 时尝试创建，启动失败只尝试删除一次。成功后不再 POST，不读 TCB，不做自删除：退出保留一个 dormant 任务，要求镜像及其栈始终保留。魔数仅约束同一份 RAM，重装后失效。未验证 OEM 改模式时槽位、任务与栈的寿命，禁止重载、复用或假设任务能跨断线存活。
- 无直接 MMIO、USB 写、IRQ/DMA 配置、闪存写、文件调用、额外指令控制或看门狗重配；不替 OEM 保证调度、缓存、声音或固件内部无硬件活动。实例最多 3000 帧，帧间请求等待 20，约 60 秒，实际间隔受调度影响；等待错误、检测到倒退、守卫破坏或达到上限则请求退出。轮数上限覆盖时钟停止但 OEM 调用仍返回的情况，不涵盖 OEM 卡死、ext_tsk 意外返回或任务被停调。无新增硬件功耗测试。
- [拔线后 Logo/黑屏](../../../workbench/docs/boot04/usb_index.md#L13) 可能导致记录完全丢失；弹出或模式回零没有证明传输排空、卡就绪、缓存同步、OEM 重挂和稳态。无独立恢复证据前不设保存分支。后续需先证明槽位保留、任务清理和非 USB 非写卡读出途径，或独立证明介质恢复与排他门槛后重新设计持久化。

## 复现与模型

从 BetterM1 工作区根运行（相邻 workbench 提供 B611 同版编译工具、启动汇编和链接脚本；PATH 需 GNU Arm Embedded，Python 需 unicorn）：

```powershell
workbench/.venv/Scripts/python.exe -B BetterM1-Labs/modules/usb_ram_probe/check.py
```

`check.py` 先调用 `build.py`，ARM926EJ-S A32 soft-float `-Os -Wall -Wextra -Werror`；产物在 `BetterM1-Labs/out/usb-ram-probe/`。本次 `M1PLUS.BIN` 57120 字节，SHA256 `e850e7903dbfeea7cda8fc162a1e102da051716c3fd8ca09e7d1051e7ddfdb4c`。本版 slot 非缓存别名 `0x415DA320`，总计 56320 字节，含 8192 字节栈；GCC 静态栈 observe 48、yl_entry 56 字节，不含 OEM 下游和异常开销。slot+8256 为 8 个小端 u32：USR1、版本、CPSR、任务 ID、状态、起始 tick、有效帧数、最大间隔；其后连续 `(相对毫秒, 模式前, 弹出候选, 模式后)` 四个 u32。状态按源码顺序 0 初始化、1 创建异常、2 启动异常、3 删除异常、4 运行、5 时间上限、6 帧数上限、7 时钟异常、8 等待错误、9 守卫异常。状态更新先于退出，不证明已休眠。

Unicorn 2.1.4 对实际镜像检查头、32 位补和、入口返回、调用参数、模块访问范围与采样顺序；13 案：上下文、初始忙、创建/启动/删除错误、启动时模式竞态、等待错误、守卫损坏、时钟倒退、长间隔、跨变化读取、含计时回绕的合成模式/弹出序列、冻结时钟。合成序列逐帧比对 3000 帧。OEM 调用打桩，任务串行模拟，别名独立映射；不验证完整固件、真实中断、缓存一致性、声响、USB 事件因果或硬件时序。
