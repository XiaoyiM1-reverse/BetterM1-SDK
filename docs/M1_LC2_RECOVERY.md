# Lab2-C 日志恢复视图与受门控重启

状态：2026-12-28。**这是 SDK 的纯软件恢复判定和日志保护层，不是 M1 板级交接
后端，也没有接入 YILoader 或任何镜像。** 它只读取内存里的
[固定记录日志](M1_LC2_JOURNAL.md)，不调用设备回调、不访问 SDHCI，也不证明
上一次的 SD 操作真实发生过。

公开头文件：[core/m1_lc2_recovery.h](../core/include/core/m1_lc2_recovery.h)；
实现：[core/m1_lc2_recovery.c](../core/m1_lc2_recovery.c)；主机测试：
[tests/test_m1_lc2_recovery.c](../tests/test_m1_lc2_recovery.c)。

## 为什么还要一层恢复视图

原始 `m1_lc2_journal_start()` 会先清零旧日志。如果启动路径一见日志非空或实验
入口再次触发就调用它，会把上一次异常留下的唯一证据擦掉。应用还容易把
`ARMED` 或最后一阶段误当成通过。

`m1_lc2_recovery_inspect()` 只读可信前缀并给出判定；`can_start()` 只在状态
为 `EMPTY` 或 `COLLECTED` 时允许开始新实验。`begin_run()` 把检查和
`journal_start()` 串起来，其他状态原样拒绝且不改日志一个字节。原始日志 API
仍在，调用者仍须自己保证串行访问。

## 判定

| 状态 | 含义 | 可开始新 run |
|---|---|:---:|
| `EMPTY` | 可信前缀为空且整份存储为全零 | 是 |
| `UNFINISHED` | 有可信前缀，没有 `FINISHED` 或 `OWNERSHIP_UNKNOWN`；可能仅到 `ARMED`，也可能到后续任一步 | 否 |
| `NEEDS_COLLECTION` | 前缀在最后一个 `FINISHED` 记录结束；先上报/保存，不能重跑 | 否 |
| `COLLECTED` | 最后是 `FINISHED`，或 `FINISHED|COLLECTED`；允许保存过的调用者开始新 run | 是 |
| `OWNERSHIP_UNKNOWN` | 可信前缀有 `OWNERSHIP_UNKNOWN`；即使后面有 `FINISHED` 也仍不可当作恢复成功 | 否 |
| `INCONSISTENT` | 不是本写入器产生的安全状态，例如首槽是半条/损坏、只有 `COLLECTED` 没有 `FINISHED`、`FINISHED` 后面又出现普通记录、多个互不相连的完成态 | 否 |
| `INVALID_ARGUMENT` | 空指针 | 否 |

合法完成形状有两种：一个末尾 `FINISHED`；或者末尾是一条
`FINISHED|COLLECTED`（其前可以紧邻一条 `FINISHED`）。超过一条额外的终态、
收集标记后再写记录等都会得到 `INCONSISTENT`。`INCONSISTENT` 和尾部非零都
不能成为“清掉重来”的理由。

`view` 还给出 `valid_records`、`tail`、`run_id`、最后一阶段/标志、最后一记录
的副本，以及**最早**一条带失败信息的记录的 `failure_stage`、
`failure_reason` 和 `detail[0..6]`。因此追加“已收集”标记不会抹掉先前失败
发生的时间。读取期间不改任何字节。

## 上报、标记与新一轮

- `m1_lc2_recovery_mark_collected()` 只在状态为 `NEEDS_COLLECTION` 时追加一条
  `STAGE_COMPLETE`、`FINISHED|COLLECTED` 的普通提交记录。旧前缀原样保留；
  它不修改旧记录，也不保存文件。
- 这个函数只是“调用者已经把报告交出去/保存了”的本地标记。**它不验证保存
  是否成功、不执行提示音，也不代替恢复成功的实机证据。**
- 若日志满、尾部为半条，标记可能返回 `FULL` 或 `TAIL_INCOMPLETE`；此前可读
  前缀仍在，不能假装已收集，也不能调用 `start()` 清零。
- 只有当 `EMPTY` 或 `COLLECTED` 时，`m1_lc2_recovery_begin_run()` 才调用
  `m1_lc2_journal_start()`；`UNFINISHED`、`NEEDS_COLLECTION`、
  `OWNERSHIP_UNKNOWN`、`INCONSISTENT` 都返回 `PRIOR_STATE` 且字节不变。

恢复顺序仍是设计要求的“先检查并上报旧的，后决定是否重跑”。这层代码不执行
真正的上报，也不控制相机交互；接入启动层时必须先完成只读展示/原厂文件保存，
成功后才能调用 `mark_collected()`，不能倒过来。

## 已验证与未验证

`test_m1_lc2_recovery` 检查：空日志只读；半条首槽判为不完整且拒绝清空；
`ARMED`/中间阶段/失败字段聚合；未收集时 `begin_run()` 拒绝且字节不变；追加
收集标记后旧前缀保留、状态变为 `COLLECTED` 且可开始新 run；未知所有权即使
后来出现 `FINISHED` 也继续阻止；多种终态乱序/重复判为 `INCONSISTENT`；
满日志和半条尾不能收集，但已有前缀仍可读。

2026-12-28：Debug 完整 CTest **12/12**。ARM 交叉编译（`arm-none-eabi-gcc`，
`arm926ej-s`、ARM、`-Os`、`-ffreestanding`、`-Wall -Wextra -Werror
-fstack-usage`）通过：recovery 对象
text **820 B**、data/bss 0。静态栈帧：`inspect` 48、`can_start` 0、
`begin_run` 144、`mark_collected` 176 B（未计调用链）。该对象的未解析符号只有
三个 `m1_lc2_journal_*` 入口与 `memset`，没有 MMIO、SD、DMA、IRQ 或文件函数。

**仍未完成：**没有 M1 专属的停原厂提交、在途排空、DMA/IRQ 处理和恢复后端；
没有把本层或日志链接进 YILoader/新镜像，没有真实非缓存 RAM 地址、掉电保持
或重启取回证据。现有可加载包仍是之前的拒绝门，**不是 Lab2-C**。
