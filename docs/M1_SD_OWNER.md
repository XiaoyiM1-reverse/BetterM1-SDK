# M1 SD 独占会话：SDK 自有的拒绝式准入门槛

2026-12-28。[接口](../bsp/include/bsp/m1_sd_owner.h) ·
[实现](../bsp/m1_sd_owner.c) · [主机测试](../tests/test_m1_sd_owner.c)

## 当前状态

**这不是已实现的真实 M1 交接，也不是 Lab2-C 通过记录。** 本版新增了由
SDK 自己持有并检查状态的 `m1_sd_owner` 准入对象：调用者不再能用
`m1_sd_probe` 的 `owner_acquire` / `owner_restore` 回调向高层探针注入
一个“返回 0 就当作取得所有权”的答复。`m1_sd_owner_init()` 需要的仍然是
板级声明参数，但取得与恢复函数是 SDK 的内部实现，不是由 YILoader 提供。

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

现有 B6.10–B6.19 的静态、模型和实机证据支持以下限制：

- 原厂有局部 CMD12→复位→CMD13 和独立卡状态轮询，但没有找到覆盖全部
  Worker、照片任务、块级旁路及派生回调的冻结接口；Worker 等待时实机仍
  观察到写入。
- `3147D8` 附近有格式化路径，不能当卸载；全卷同步/无损卸载、DMA1 释放、
  主机 DMA 边界、IRQ 收尾和卡内部完成没有被组合成一个已证实的交接。
- 半按加载发生得太晚，原厂文件和调度任务已经运行；模块内写 SDHCI、
  复位或等待固定时间都会与未知的在途事务竞争。一次未重启不能证明是独占。

因此本版选择把接口边界改对并保持拒绝，避免用桩回调或“看似能读一次”的
危险路径制造 Lab2-C 已通过的假象。前一版
[SDK 证据门](../../workbench/docs/boot04/lab2c_sdk_gate.md) 的镜像没有链接本模块，仍然只做旧拒绝路径
的镜像自检。2026-12-28 另增
[`lab2c_owner_gate`](../../workbench/docs/boot04/lab2c_owner_gate.md)：
它在 workbench 中真正链接并调用本模块，经 3.2-f2 首次半按路径检查非法配置、
别名重叠、非法范围和两次拒绝，报告写入 `YILOG/YLOWGATE.BIN`。该镜像的
6 项主机解码器测试、目标交叉编译和本地 m1ref 模拟流程通过，**尚未上机，
只验证拒绝路径，不是 Lab2-C，也不是新的可读卡后端**。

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
