# M1 SD 独占会话：SDK 自有的拒绝式准入门槛

2026-12-28。[接口](../bsp/sd/include/bsp/m1_sd_owner.h) ·
[实现](../bsp/sd/src/m1_sd_owner.c) · [主机测试](../tests/test_m1_sd_owner.c)

## 当前状态

`m1_sd_owner` 由 SDK 持有并检查准入状态。与低层 `m1_sd_probe` 不同，
该接口只接受板级声明参数，不接受调用者注入的 `owner_acquire` 或
`owner_restore` 回调。当前不具备实板交接能力。

目前这个内部实现没有可验证的 M1 交接动作可执行，所以**固定拒绝**。
`m1_sd_owner_init()` 成功后状态为 `M1_SD_OWNER_BLOCKED`；通过
`m1_sd_owner_probe_evidence()` 发起一次探针时，只增加
`acquire_attempts` / `refusals`，原因记为
`M1_SD_OWNER_REASON_M1_HANDOFF_UNPROVEN`。返回值为
`SD_PROBE_DENIED` / `SD_NOT_ACQUIRED` / `SD_INVALID`；
`events` 为空且扇区数据不清零为有效结果。不会调用
`m1_sd_prepare()`、SDHCI 寄存器接口或 `restore`。

接口故意没有“激活”或“已取得”的状态或测试钩子。将来只有 SDK 内实现了
有界的停新提交、在途完成、DMA/IRQ 收尾、重新初始化和已验证恢复，并为
这些步骤给出正反证据，才应扩展状态机；不能通过加一个回调或让调用者传入
真值来绕过。

## 输入、输出和别名边界

- 参数检查沿用 `m1_sd_probe_init()`：claim 必须包含独占、DMA 已停、
  1 位识别总线及设备映射，`source_hz != 0`，预检预算不小于模型的稳定
  样本数。无效输入返回 -1，owner 状态为 `M1_SD_OWNER_INVALID`。
- `m1_sd_owner_probe_evidence()` 要求 owner 已成功初始化。证据对象若与
  **整个 owner 对象**的任一字节重叠，返回 `SD_PROBE_INVALID` 且不修改
  owner，也不开始申请；这比旧探针只与 `sd_probe_bus` 子对象做重叠检查
  更严格。此检查只说明内存安全，不增加任何所有权。
- 有效范围内的调用每次都显式拒绝；第二次调用、非法 LBA 或预算不足都
  不会引出任何设备 I/O。计数只用于观察，不是所有权证明。

## 为什么还是“拒绝式”

独占访问要求阻止其他使用者提交新请求、排空在途事务，并确认 DMA、IRQ 和
卡内部操作均已收尾。单次空闲采样、控制器复位或测试回调返回成功都不足以
满足这些条件。SDK 尚无经过实板验证的交接实现，因此准入对象不会开启会话。

### 如何区分采样与交接

| 检查 | 能说明什么 | 仍需证明什么 |
|---|---|---|
| Worker 正在等待、队列首项为空 | 该任务在该次采样的状态 | 其他生产者（如独立保存任务）已停止提交；接收回调不会再投递 |
| Host 状态当前无忙、且 DAT0 已释放 | 观察窗口有效时，当前采样没有看到对应活动 | 先前请求均已成功收尾，未来没有另一个使用者访问 Host |
| DMA1 可用、已收到通知 | 符合某个轮询或通知条件 | 续段、回调、设备侧还有无尾处理，控制器和相关 IRQ 是否已交还 |
| CPU 已屏蔽 IRQ/FIQ | CPU 不再接受对应异常 | DMA 是否仍在运行、外设和中断控制器有无挂起、原厂完成处理是否能继续 |

排空与隔离各需独立判据；重复瞬时采样不构成两项交接动作。参见 [SDOWN-01](M1_EVIDENCE.md#sdown-01)和 [DMA 参考](M1_DMA.md)。

把失败按是否改变原厂硬件状态分开处理：尚未改动时恢复临时 CPU 屏蔽并返回已知的原厂路径；改动后须有按修改范围评审过的恢复流程，不可仅恢复 CPSR 或回写整份寄存器快照。前一类同样要验证返回路径，本节不声称 SDK 已实现任一交接分支。

[OFF 收尾](M1_POWER.md)不构成 SD 同步卸载；仍须独立识别最后一笔 SD 请求及恢复后的第一笔请求。设备分流证据见 [PWR-01](M1_EVIDENCE.md#pwr-01)。

## 验证

在 SDK 根目录用现有 CMake 构建，Windows 多配置生成器需带 `-C Debug`：

```powershell
cmake --build build --config Debug --parallel
ctest --test-dir build -C Debug --output-on-failure
```

新增 `test_m1_sd_owner` 覆盖：非法配置；首次和再次调用均只拒绝；原因、
次数、无意外 restore、无控制器接口、事件为零、扇区和参考内容；非法范围
不增加尝试；证据与 owner 重叠时拒绝且不改写 owner。2026-12-28 本机全量
CTest 10/10 通过。ARM GCC 交叉试编 `m1_sd_owner.c` 得到 text 312 B、
data/bss 0；同组选项下 `m1_sd_probe.c` 为 text 472 B，未构成新镜像大小
承诺。以上均为主机或编译验证，不是相机上的成功读卡证据。
