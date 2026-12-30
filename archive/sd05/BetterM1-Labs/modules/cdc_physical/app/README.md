# 物理 CDC ACM 回显 ELF

`TEST.ELF` 使用 BetterM1 SDK 随附的 TinyUSB 0.21 CDC device stack。全速 EP0 为 64 B，二进制回显使用 `0x01` OUT / `0x82` IN，CDC 通知端点为 `0x83` IN。无 MSC、串口文本、宿主日志、SD 文件访问或 OEM USB 标识。未设置 DTR 时不做回显；同一个正在连接的会话内，应用保留未被 TX FIFO 接受的字节。断开、复位、关闭 DTR 或会话到期时不保证保留在途数据。

在三个仓库的共同父目录运行（`$Vid`、`$UsbPid` 是为该实验准备的 USB 标识）：

```powershell
python BetterM1-Labs/modules/cdc_physical/app/build.py --vid $Vid --pid $UsbPid
```

需要 ARM GNU Toolchain、BetterM1-SDK 和 YILoader 源码；`--cc`、`--sdk`、`--yiloader` 可指定位置。默认离线输出在 BetterM1-Labs 的 `out/cdc-physical-app`，包括 `TEST.ELF` 与链接映射 `TEST.map`。生成物不包含 libc、动态依赖或启动代码，只使用本地字节复制/填充和必要的 GCC 辅助例程。

| 契约 | 值 |
|---|---|
| 入口 | ARM AAPCS `int32_t module_entry(const struct yl_api *)`，`0x015e4000`；由加载器初始化各装载段和栈，模块不调用 ABI 服务 |
| RX / RW | RX 低地址取指；RW VMA 与 LMA 都使用 `0x40000000` 非缓存偏移；物理区间互不重叠 |
| 槽尾 | 装载段不得进入 `0x015f1fe0` 起的保护区；随后保留 8 KiB 栈 |
| 会话 | 默认禁用；`--oneshot --run-ms 30000` 实验配置使用 30 秒目标窗口，接管时钟后不返回。上电前置检查失败可返回 -1。 |
| 速度 | 复位时读取 MAIN[6]，FS/HS bulk 最大包长分别为 64/512 B，EP0 固定 64 B。 |
| 释放 | DCD 安全停止后才释放 TinyUSB 及板层；DCD 停止失败时保留整个映像，不返回加载器 |

构建成功只验证产物格式与链接布局。是否启动 USB 由实际板级和 DCD 的独立准入决定；默认没有打开准入，构建不会访问相机或 USB 硬件。

安装 Unicorn 的离线环境可运行 `python BetterM1-Labs/modules/cdc_physical/app/check.py BetterM1-Labs/out/cdc-physical-app/TEST.ELF`。它验证 4 种被破坏的 ELF 头会遭拒绝，并在完全不映射 MMIO 的 ARM 环境中检查默认镜像返回 -1 且栈保护区不变。
