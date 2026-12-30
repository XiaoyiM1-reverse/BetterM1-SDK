# CARD02 FAT32 只读回传

SDK 配置 `-DBETTERM1_FATFS=ON -DBETTERM1_FATFS_READONLY=ON`，链接 `BetterM1::CardVerify`，包含 `card_verify.h`。可在本目录独立运行主机测试：

```sh
cmake -S . -B build
cmake --build build --config Release
ctest --test-dir build -C Release --output-on-failure
```

`card_verify_run(dev, size, &report, visit, send, ctx)` 同步执行一次。调用者先取得已初始化的独占块设备或分区视图；驱动器 0 必须空闲且未绑定。调用期间由上层串行化所有 FatFs 和介质访问，禁止中断上下文、回调重入、修改 report 或换卡。模块不负责探卡、获取物理所有权、操作寄存器或释放设备。传输故障后按 BSP 约定退役视图并重新打开。

1. 绑定、立即挂载并确认 FAT32。`device_bytes` 是视图总容量；`data_bytes` 为完整数据簇总容量（含已占用簇），`cluster_bytes` 为簇大小。只读 FatFs 未启用 `f_getfree`，这里不报告剩余空间。
2. 枚举 `0:/BETTERM1` 第一层，逐项 `visit(ctx, name, size, directory)`，按 SDK 8.3 短名返回。`entries` 是交给回调的项数。
3. 仅接受 0、1、511、512、513、4096、32768、65537、1048576 字节，对应 `F{size:07d}.BIN`，例如 `F0000513.BIN`。以 `FA_READ` 打开，长度必须完全匹配。按偏移递增调用 `send(ctx, offset, bytes, count)`，每段 1–512 字节，空文件无数据回调。两个回调均必填，指针只在回调内有效，返回非零立即取消。`sent` 仅累计接收成功的字节数。
4. 关闭已打开对象，卸载并解绑，挂载失败也解绑。仅 `CARD_VERIFY_OK` 表示完整回传；错误时丢弃部分输出。主机应独立与 CARD02 样本清单比较 CRC32、SHA256；模块本身只检查长度和读取结果。

静态存储为一个 FATFS、512 字节缓冲和忙标志，无堆分配。目录和文件对象分阶段在栈上使用。单次最多 2048 个数据回调，另计目录与 FAT 读取；块设备超时、回调时限和看门狗由上层管理。固件体积、峰值栈和功耗需按目标构建和硬件实测。

主机测试只在 SDK 内存虚拟盘上构造独立夹具（不是 CARD02 正式样本），然后切换为只读并记录写入、同步计数。检查非连续簇 4→9 的 513 字节逐字节结果、空文件、缺失、长度错误、取消和挂载读故障。验证阶段无新增写入或同步请求；不测试真实硬件或写入流程。
