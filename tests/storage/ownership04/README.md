# SD 所有权 04：离线交接规格

在此目录运行（主机 C11）：

```sh
cmake -S . -B build
cmake --build build --config Release
ctest --test-dir build -C Release -V
```

`owner_denial` 复用 SDK 的 [门禁回归](../../test_m1_sd_owner.c) 与实际 owner、adapter、probe。预检、开卡和读卡入口全部为 `abort()` 断言，未链接 MMIO 或传输实现。对有效输入只接受 `SD_PROBE_DENIED / SD_NOT_ACQUIRED / SD_INVALID`、零事件和零恢复调用。`owner_model` 是独立的串行轨迹检查器，不链接 SDK 或 FatFs；证据位仅描述模拟事件，绝非实板授权。每个模拟 Host 共用一个对象，调用者串行派发，票号严格递增且不回绕。单步固定空间和时间，MSVC x64 会话 16 字节；无板上资源、时序或功耗测量。

## 缺口与失败处理

- [owner](../../../bsp/sd/src/m1_sd_owner.c#L12-L28) 始终在预检前阻止交接；[adapter](../../../bsp/sd/src/m1_sd_probe.c#L28-L44) 在假定获准后预检失败会尝试恢复；[probe](../../../bsp/sd/src/sd_probe.c#L25-L56) 对未知交接或恢复失败锁定该 bus，正常读完先还总线再比较。单扇区探测不授予后续文件系统租期。
- [CardVerify](../../../middleware/fatfs/card_verify/card_verify.c#L76-L106) 用 `busy` 防本模块回调重入，非跨任务原子锁。失败挂载也尝试卸载，卸载报错仍解绑；单个 `CARD_VERIFY_IO` 无法区分正常清理后的读错与清理失败。需额外清理证据。流取消或校验不符须丢弃部分结果。
- [DevFS](../../../middleware/fatfs/development/devfs.c#L62-L114) 的 `phase` 只管本模块，挂载可能创建目录或恢复备份，故写权限必须先于挂载。`devfs_unmount` 要求 IDLE 和同步成功；`devfs_discard` 忽略卸载结果，不证明持久化。读写与只读为不同 FatFs 编译配置，本模型不把两者链接为同一卷。
- [diskio](../../../middleware/fatfs/diskio.c#L14-L19) 的绑定是单指针赋值，无持有者或代次检查。[blockdev](../../../bsp/sd/include/bsp/blockdev.h#L23-L38) 要求外部串行并在传输错误后退役所有视图。局部状态不证明 OEM 已停。

模型：`FREE → RESERVED → HELD → BOUND → ACTIVE → MOUNTED(待卸载) → DETACH → RETURNING → FREE`。明确未改变才从 RESERVED 直接退出；预检失败从 HELD 转 RETURNING；挂载失败按可能已注册处理。校验失败保留 `FAILED`，确认关闭、写路径同步、卸载、解绑、退役视图及恢复后才允许新会话，恢复不会把原操作改判成功。任一清理证据缺失或交接不明进入终态 `LOCKED`，禁止自动重试。测试分别覆盖两种客户的五条路径、逐位缺证、错误顺序、重入和过期票号。`BIND` 表示预检成功且已绑定；失败或未知的部分交接以 `UNCERTAIN` 隔离。

## 真正待确认（见 [板级要求](../../../docs/M1_SD_OWNER.md#L33-L52)）

1. 哪个板级原语能原子隔离全部 OEM 请求源、保存任务及回调？如何证明最后请求、续段、DMA1、外设与中断控制器挂起处理和卡内部忙均在预算内结束？
2. 设备映射、DMA 通道、时钟源、识别总线、卡身份和容量如何独立验证？谁保证唯一 Host/卷锁覆盖全部视图和回调，且介质更换后旧票失效？
3. 写许可来自何处？怎样独立确认同步持久性、异常关闭、注销工作区、解绑及所有视图退役？失败后的脏卷由谁隔离和检查？
4. 对每种已改变的硬件状态如何有界恢复或重新初始化，如何确认原控制路径及首个允许的 OEM 请求？超时或掉电后由谁判定可解除隔离？在有实测证据前保持生产门禁不变。
