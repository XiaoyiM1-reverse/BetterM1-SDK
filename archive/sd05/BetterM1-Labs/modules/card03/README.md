# CARD03：虚拟 SD 只读分片回传

这是跨仓主机回归，不是板端命令或实卡放行。将 BetterM1-Labs、BetterM1-SDK、YILoader、YILink 平级放置，在 Labs 根目录执行（CMake ≥ 3.21，Python ≥ 3.10，C11）：

```sh
cmake -S modules/card03 -B modules/card03/build
cmake --build modules/card03/build --config Release --target card03
ctest --test-dir modules/card03/build -C Release -V
```

## 数据链路与验收

1. Python 检查 CARD02 清单，构造 64 MiB SDK `virtual_sd` 的稀疏 FAT32 增量，按 `LBA:u32 + sector[512]` 喂给主机测试进程。双 FAT，文件簇隔一簇分配，避免连续读取掩盖断链。仅造样阶段写虚拟介质、同步并关闭；另用独立虚拟卡制造脏缓存反例。无磁盘设备路径或串口。
2. 单线程、独立进程，唯一 FatFs 0 号卷。介质须只读、无脏扇区、无人占用，且 `disk_status(0)` 包含 `STA_NODISK`（当前 SDK 的未绑定标记，而非物理交接证明）。`virtual_sd_open` 取得会话后，用其 `blockdev_t` 调用 `BetterM1::CardVerify`；只读 FatFs 列目录、打开固定文件、逐块读取、关闭、卸载、解绑。检查状态和关闭结果，验证期间 `VSD_WRITE/VSD_SYNC` 增量均为 0。
3. YILoader `yl_frame_encode` → 二进制标准输出 → YILink `protocol.Decoder`（每次送 97 字节）。以下类型仅在本测试进程使用，非正式命令号。序号全程从 0 连续递增，整数小端。每个文件先发 `0x70` 目录项（u32 长度、u8 是否目录、短名），再发 `0x71` 数据（u32 文件偏移、1–124 字节），每个 SDK 回调独立分片，短帧不代表 EOF。仅成功清理后发 `0x72`（u64 设备字节、u64 数据区字节、u32 簇字节、u32 目录项数、u32 文件长度、u32 已发送长度）。空文件仍须目录与结束帧。
4. PC 验证 9 次目录、卷几何、偏移、结束帧和每个字节；子进程非零、缺尾、错 CRC、合法 CRC 但错偏移、尾随数据均不接受。预期 9 文件、1,152,514 字节、11,348 帧。C 侧还测可写、脏缓存、已有所有者、其他设备已绑定、首片后取消、首扇区后拔卡/读错及重新打开；故障流仅在进程内计数，不混入正常输出。

## 实卡结论：关闭

- SDK `bsp/sd/src/m1_sd_owner.c` 当前只有 BLOCKED。主机测试即使传入四项 claims，也须得到 `SD_PROBE_DENIED / SD_NOT_ACQUIRED / SD_INVALID`、`M1_HANDOFF_UNPROVEN`，控制器回调为空、事件为零。它是负向契约测试，不是硬件探测。没有实卡后端、启用开关或命令注册。
- YILoader `transport/sd/loader.c` 的 `read_one` 使用 `r[3]` / `r[10]` 错误锁存、1024 次单扇区读上限和只读写回调；`platform/hosted_f2/lab2d_storage.c` 的 `d_host_read` 按批借用、检查、恢复并释放。整次文件读取并未持有连续的卷独占；仅 1 MiB 数据就要 2048 个扇区，原上限也不足。此实验没有调整这些限制。
- 放行前需另证 OEM、MSC 等停止新请求、在途任务和 DMA/IRQ 排空、原卷同步卸载、全程唯一所有者、卡身份稳定、超时/取消清理以及控制器恢复和原卷重挂。只读不代替交接。同步回调仅供主机，SDK 块缓冲 512 字节、YL 载荷最多 128 字节、帧最多 140 字节；虚拟卡和 Python 全流比对占用主机内存。未测板上栈、功耗、看门狗期限或实际传输时间。
