# Lab2-C 固定记录日志核心

状态：2026-12-28。**只有 SDK 的日志存储与校验核心已实现并通过主机测试；尚未接入
YILoader、M1PLUS 镜像、RAM 分区或实机。** 它不取得 SD 所有权、不写 SD 记忆卡，
也不表示 Lab2-C 已经执行。

公开头文件：[core/m1_lc2_journal.h](../core/include/core/m1_lc2_journal.h)；实现：
[core/m1_lc2_journal.c](../core/m1_lc2_journal.c)；主机测试：
[tests/test_m1_lc2_journal.c](../tests/test_m1_lc2_journal.c)。它对应
[Lab2-C 一次性实验设计](../../workbench/docs/boot04/lab2c_oneshot_design.md)中的
固定黑匣子、固定宽度字段、提交后读取和截断回放要求，但不是该设计中的完整状态机。

## 数据格式

结构全部由 32 位值组成，无指针，目标为 ARM926 的小端布局。每个提交记录 64 B，
连续 32 个槽，共 `M1_LC2_JOURNAL_BYTES = 2048` B。

| 偏移 | 字段 | 含义 |
|---:|---|---|
| 0 | `magic` | `0x4a32434c`，内存字节为 `LC2J` |
| 4 | `version` | `1` |
| 8 | `sequence` | 从 0 连续递增，由日志代码填写 |
| 12 | `run_id` | 调用者提供的运行号；同一前缀内必须相同 |
| 16 | `stage` | 阶段标签；枚举只是设计文件中的标签，库不强制状态迁移 |
| 20 | `flags` | 调用者标志，例如 `ARMED`、`FINISHED`、`COLLECTED` |
| 24 | `failure_stage` | 首个失败阶段；无失败时为 0 |
| 28 | `failure_reason` | 首个失败原因；无失败时为 0 |
| 32–59 | `detail[0..6]` | 调用者定义的 7 个固定宽度字 |
| 60 | `checksum` | 最后写入；0 表示未提交 |

校验是覆盖偏移 0–59 全部字节的 CRC-32/ISO-HDLC。计算结果若为 0，则存成 1，
使 0 只用于“未提交”。`m1_lc2_journal_prefix()` 只接受从槽 0 开始、sequence 连续、
run_id 相同且校验有效的记录。它遇到第一个无效非零槽就停止并标记
`TAIL_INCOMPLETE`；全零的下一槽标记 `TAIL_CLEAR`；32 槽均有效标记 `TAIL_FULL`。
坏槽之后的“有效”内容不进入前缀。

## API 与提交规则

- `m1_lc2_journal_prefix(journal, &prefix)`：只读扫描，返回可信前缀数量、run_id 和
  尾部状态。它是“上一次现场”的上报依据；调用者必须先检查它，再决定是否开始新一轮。
- `m1_lc2_journal_start(journal, run_id)`：先逐字节清零整个旧存储，再提交一条
  `STAGE_ARMED`、`FLAG_ARMED` 的槽 0。只有上一轮已经收集后才可以调用；它不会替
  调用者上传或保留旧日志。
- `m1_lc2_journal_append(journal, &event)`：由库填写 magic、version、sequence、
  run_id 和 checksum，调用者不能伪造顺序。`TAIL_INCOMPLETE`、满槽、未开始或
  stage 为 0 时拒绝且不改存储。它不把从未提交的尾部覆盖掉。
- `m1_lc2_journal_record(journal, sequence)`：仅当 sequence 位于可信前缀内才返回
  对应记录，否则返回空指针。

追加时先清 checksum，再依次写内容，最后在编译器屏障后写 checksum；ARM 目标还会
调用 `m1_cpu_drain_write_buffer()`。**这不会清洁 D-Cache。** 调用者必须把日志放在
固定的非缓存 RAM 映射，且不得在该区域正常初始化/搬移；是否跨重启保持仍未实机
验证。该核心假定 `start()` / `append()` 被串行调用，不提供锁、格式化、保存文件
或自动上报。

## 已验证的主机行为

`test_m1_lc2_journal` 在 `build` 下通过，当前完整 CTest 为 12/12（另见
[恢复视图与受门控重启](M1_LC2_RECOVERY.md)）：

- 未开始、无效事件、空日志与首个已提交记录的字段；以 `run_id=0xc0decafe`
  固定核对 ARMED 槽的 CRC `0x93637e13`，防止读写代码同错仍通过往返测试；
- 逐阶段追加后把每个长度的前缀单独复制，模拟后续记录丢失；
- 在下一记录任意 1–15 个 32 位字写入后模拟掉电，确认只返回旧前缀、尾部为
  `TAIL_INCOMPLETE`，且 `append()` 拒绝并不改任何字节；
- 在已提交记录注入单字节损坏、checksum 清零、sequence 或 run_id 不符，确认前缀
  在该处结束；
- 填满 32 槽后拒绝且零写入；开始新 run 后不会读到旧 run 的记录。

2026-12-28 ARM 交叉编译（`arm-none-eabi-gcc`，`arm926ej-s`、ARM 模式、`-Os`、
`-ffreestanding`、`-Wall -Wextra -Werror -fstack-usage`）通过；目标对象 text
732 B，data/bss 0 B。静态栈帧：`record_crc` 4、`prefix` 40、`start` 16、
`append` 40、`record` 32 B（均未计调用链；`start`/`append` 会经 CRC 调用链）。
此数字只是核心对象大小，不含日志的 2048 B 存储和后续启动层。主机测试与交叉
编译证明的是数据格式/软件拒绝路径，**不证明非缓存 RAM 跨重启保持、并发安全、
实板交接或实机 Lab2-C。**

## 尚未完成

日志还没有链接到任何可加载镜像，也没有与 `sd_trace`、`sd_probe_evidence`、真实
SDK 会话或 M1 板级后端串起来；`start()` 只写内存，不会保存 `\YILOG\LC2.ARM`。
真实的 M1 停提交/排空/恢复后端、实板初始化、一次 CMD17、报告持久化和重启回收
编排仍待实现。当前可加载仍是此前已验证的 [owner 拒绝门](../../workbench/docs/boot04/lab2c_owner_gate.md)，
不是 Lab2-C。
