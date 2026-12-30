# ONLINE-02 固定 RC1 交接模型（仅离线）

在 BetterM1-Labs 根目录运行 `python -B modules/online02/handoff/check_handoff.py`。依赖同上级 check_online.py，编译临时目录在 handoff 内。无设备、文件路径、入口地址或任意镜像参数；LOGGER 仅生成三项可信表。没有增加协议命令或修改接收器。

- 真实路径：复用 check_online.fixtures 的长度/SHA-256 锁、YILink Client、ArmPeer 的 ARM926 字节流、双槽提交与回读。FINISH 只发生一次，上传正常完成才继续；即使 RAM 已发布，丢 ACK 也结束本轮。检查应答队列为空、parser.used 和 pending.size 归零。按当前非 LTO 版本的 nm 符号读 active、published 和 slots（2 × 4096 B），逐字节比对固定样本。依赖 ARM 小端布局，parser.used 偏移 8、pending.size 偏移 0。
- 模型条件：单线程、无并发写入。暂停接收、发送完成、屏蔽 USB 中断、DMA 空闲、USB 所有权释放由测试依次假定或注入失败，非 CDC 驱动观测。失败结束该轮，不声称 USB 已恢复；下一故障用例重置流。成功返回后以流重置、重新 HELLO、RAM 回读模拟恢复，不代表真实 USB 重枚举。
- 第二个 ARM926 实例接收已发布快照，运行 test_image.build 编译的 yi_image_load 和 SDK。检查报告、计划、两段内容与补零后才映射低地址 RX 首页（两样本代码分别 60/52 B）。宿主模拟 SP 切换和 LR 返回哨兵，非板端汇编；装载栈 16 KiB 在样本运行时只读，独立样本栈 4 KiB，8 字节对齐，检查栈底及装载槽尾各 32 B、宿主栈不变、PC/SP 和返回值。装载/样本指令上限 500 万/10 万。未验证真实缓存、别名一致性、内存预算、中断时序或功耗。
- 成功：同一接收器槽 1 → 0，HELLO → 42、TIMER → 3，入口钩子累计两次。失败：丢 ACK、半帧、残留应答、待提交、元数据、暂存内容、五项 USB 条件、装载中及装载后内容变动，共 13 种，均不得进入样本。
