# BetterM1-SDK 组件选型、开发路线与资源预算

本文是组件规划，不是已移植清单。SDK 面向 ARM926EJ-S，优先保持裸机构建并解决 M1 特有的硬件问题。现有 [SD 单扇区探针](SD_PROBE.md) 和 [独占准入接口](M1_SD_OWNER.md) 已有主机模型测试；实板独占后端尚未实现。

## 1. 边界与开发方式

保留原厂共存扩展、独立运行固件两条路径，共享 SDK，不共享硬件所有权假设。原厂入口、保存报告等版本相关适配留在实验工程。SDK 的板级实现、通用驱动、第三方适配分别放在 `bsp/`、`drivers/`、`middleware/`，见[目录规范](SDK_STRUCTURE.md)。核心库不强依赖文件系统、USB、GUI 或 RTOS。

单人阶段采用规格驱动的独立实现，不要求分组。每个模块随手记录公开规范及版本、实验编号、观测值与未知项、实现来源、测试结果。参考手册描述硬件约束而非原厂实现；保留实测与推断的区别。后期按模块审查、拆分，必要时按审过的规格独立重写。事后移动文件不等于开发时已经隔离。

第三方源码尽量原样保留，固定版本、来源、校验值、许可、补丁和启用配置。按实际纳入的子目录核查分发条件。架构参考不等于源码依赖，主机工具不进入相机镜像。

## 2. 开发路线与验收条件

2026-12-29：Lab2-C RW5 在已初始化卡上通过一次 [PIO 单扇区读写、读回与恢复](../bsp/sd/README.md)。这是 HOSTED 共存路径，独占交接、冷初始化与异常恢复仍需单独验收。下表字母是 SDK 组件阶段，不等于 Lab2 实验编号。

### Lab2-D：存储接口与验收顺序

| 阶段 | 实现与验证 |
|---|---|
| D1 通用块设备与 FatFs 适配 | 提供多扇区读写、同步、状态和容量。先循环 CMD17/CMD24，验证不同 LBA、跨扇区完整性、范围溢出、部分失败、超时和恢复，记录吞吐与 CPU 忙时。FatFs 的 `diskio` 作为独立适配层，核心 SDK 不引用 FatFs 类型。 |
| D2 FatFs 文件访问 | 固定上游版本与许可，先在虚拟盘测试完整读写，再实机 FAT32 短名只读挂载，覆盖目录、定位、碎片、跨簇、EOF、坏链和拔卡。确认卷独占后才验证创建、写入、同步、关闭及重挂载读回。RW5 写预留数据区不等于可与原厂同时修改 FAT。 |
| D3 性能优化 | 以 D1 为基线，按需评估 CMD18/CMD25、CMD12 停止与异常恢复，再评估外部 DMA1。比较吞吐、首块延迟、CPU 忙时、非对齐缓冲和错误率；明确缓存、取消和 IRQ 归属，确认 DMA 停止后才能回退 PIO。保留 PIO，4-bit 与提速另验。 |

`disk_initialize` / `disk_status` 区分已借用和冷初始化；`disk_read` / `disk_write` 处理连续扇区请求；`disk_ioctl` 按配置实现 `CTRL_SYNC`、容量、512 B 扇区和擦除块参数。同步须确认写完成，未知参数不伪造；首版关 TRIM，时间戳按 RTC 配置选取。实机写入只限明确归属的测试区。

**D1 后并行推进 BOOT-05A 与 D2。** 固定 LBA 直接使用块设备，文件路径经 FatFs → diskio → 块设备；两者共用 ELF32 加载器。P1 不等待 FatFs 或 DMA。CHAINLOAD 和 NATIVE 以同一 `MAIN.ELF` 为源，官方 IPL 路径需 PC 离线转换。详见 [YILoader 启动契约](https://github.com/XiaoyiM1-reverse/YILoader/blob/main/docs/MAIN-ELF.md)。

### SDK 组件阶段

| 阶段 | 范围 | 进入下一步的证据 |
|---|---|---|
| A 平台与交接 | 明确可用 RAM、栈与异常路径、时钟、真实计时、IRQ、缓存、DMA 一致性和外设归属 | 验证内存分区和有界等待；访问外设前验证独占交接，归属未知时只做离线测试 |
| B 只读存储 | 复用[现有 SD 轮询基础](M1_SD.md)，块设备 → diskio → FatFs；先 FAT32、单文件、短名 | 先镜像后实卡；核对跨簇、碎片、EOF、坏链、拔卡、超时和内容摘要，确认零写入 |
| C 独立加载与可选存储扩展 | 确定第二阶段加载地址和容量；按需求单独启用 exFAT、长文件名、写入 | 镜像边界与返回路径验证；写入另验独占、同步、掉电与重挂载。exFAT 需长文件名支持 |
| D 交互分支 | USB 先 CDC；显示先静态测试与按键，再局部 UI；两者可分别评估 | USB 枚举、收发、拔插恢复；显示验证行距、像素格式、刷新带宽及峰值。MSC 与本地文件系统禁止同时写同一卷 |
| E 成像与调度 | 传感器、镜头、ISP、预览、JPEG、RAW；确有并发需要才引入 RTOS | 以预览与拍摄并发时的帧率、丢帧、栈水位及峰值 RAM 验收；UVC 另核 USB 有效带宽 |

## 3. 选型记录

| 领域 | 优先方案 | 备选、限制与参考 |
|---|---|---|
| 内核与 BSP | ARM 公开手册，独立实现启动、CP15、Cache/MMU、异常、时钟、IRQ、Timer、GPIO、PinMUX、DMA | U-Boot、Linux ARM/MMC、XBoot、NuttX、Zephyr 参考分层；CMSIS 只参考接口风格，不套用 Cortex-M 外设 |
| 存储 | [FatFs](https://elm-chan.org/fsw/ff/) 同一源码分只读引导与完整应用配置 | 空间确实不足再评估 Petit FatFs；littlefs 仅供可能的内部 Flash 配置区，不替代相机卡格式 |
| USB | [TinyUSB](https://github.com/hathach/tinyusb) 与 [CherryUSB](https://github.com/cherry-embedded/CherryUSB) 同配置择一 | 先核控制器 IP、PHY、端点、DCD、DMA 对齐及缓存，再比大小。USBX 备用；MSC、HID、Vendor、DFU、UVC、音频逐项启用。PTP/MTP 单独评估；PC 端 libusb、libgphoto2 |
| 调度 | 裸机优先，保留 OS 抽象 | FreeRTOS Kernel、RT-Thread、ThreadX 比较 ARMv5 移植、异常返回、节拍及任务栈；NuttX 作完整系统备选 |
| 显示 | [LVGL](https://github.com/lvgl/lvgl) 局部刷新、裁剪字体，优先独立 OSD 层 | 先确认硬件图层；FreeType、ThorVG 按需，Nuklear 备用，Dear ImGui 偏主机调试。实时视频避免经 GUI 全帧复制 |
| 图像 | 硬件 JPEG 优先，TJpgDec 缩略图，libjpeg-turbo 备选 | ARM9 无 NEON，实测吞吐；LibRaw、RawSpeed、ExifTool、Exiv2、OpenCV、darktable、RawTherapee 主要用于 PC 验证 |
| 诊断与工具 | nanoprintf、固定环形日志，按需 letter-shell、EasyLogger | RTT 参考日志机制；保留 CTest，按需 Unity/Ceedling、Kconfiglib、Doxygen、Sphinx |

相机架构参考：Magic Lantern、CHDK 看原厂共存与模块接口；OpenIPC 看板级和传感器管理；OpenMV、libcamera 看相机 API 与管线；AXIOM 看成像系统；gPhoto、Sony-PMCA-RE 看主机工具分层。均非默认引入项。

## 4. 镜像存储与运行内存

**下表为评估用增量预算，不是库的实测大小或保证值。** 每行是独立试编目标；KiB = 1024 B。镜像列预算代码、常量及初始化数据；工作 RAM 列预算额外状态与缓冲，不含驻留镜像和共用主栈。超出即检查配置或推迟，不据此直接分配地址。

| 单项试编配置 | 镜像增量目标 | 工作 RAM 目标 | 主要变量 |
|---|---:|---:|---|
| FatFs 只读，单卷单文件、512 B 扇区、共享窗口、无 LFN | ≤ 8 KiB | ≤ 2 KiB | 卷对象、文件对象和共享窗口；SD 传输缓冲另列 |
| FatFs 读写 + exFAT + LFN，单卷单文件 | ≤ 32 KiB | ≤ 8 KiB | 替代上一行；另算字符表，核对 LFN 工作区位于栈、堆或静态区 |
| TinyUSB 或 CherryUSB，设备端 CDC 单实例，含移植层 | ≤ 24 KiB | ≤ 8 KiB | FIFO、端点、事件队列、DMA 描述符；例如收发各 512 B 已占 1 KiB |
| nanoprintf + 环形日志 | ≤ 4 KiB | ≤ 2 KiB | 关闭浮点，命令行另测 |
| TJpgDec，默认配置分块输出 | ≤ 10 KiB | ≤ 4 KiB | 不含输出帧、文件对象与缩放后缓存 |
| LVGL 精简菜单，应用阶段 | ≤ 256 KiB | ≤ 64 KiB | 另算绘图缓冲、字体、图片、帧缓冲和任务栈 |
| 可选 RTOS，基础调度 | ≤ 32 KiB | ≤ 8 KiB | 另算每个任务栈、队列和应用堆；例如 4 个 4 KiB 栈再占 16 KiB |

**预算依据与敏感项**

- [FatFs 应用笔记](https://elm-chan.org/fsw/ff/doc/appnote.html)：上游 ARM7 32 位 GCC 示例 `.text` 最小只读 3.7k、默认只读 4.9k、默认读写 10.5k，不是 ARM926 实测。短名引导无需装入长文件名转换表；文件名编码表和显示字库分开核算。
- [TJpgDec 上游](https://elm-chan.org/fsw/tjpgd/00index.html)：代码及常量约 3.5–8.5K，工作区约 3.5K。其余库预算是项目设定的试编门槛，不是跨平台引用值。
- 显示按 `对齐后行字节 × 行数 × 缓冲份数`。假设 640×480 RGB565、无行填充（非实机参数），全帧单缓冲 600 KiB、双缓冲 1,200 KiB；双 20 行绘图区仅 50 KiB，但若控制器仍需全帧扫描区应另加。1,000 个 24×24、4 bpp 字形的未压缩像素约 281.25 KiB，未含索引。RAW、预览、编码缓冲按同时存活的时段另计。

## 5. 后续引入组件时如何实测

1. 固定目标 ISA、编译器、优化、LTO、链接脚本与相同入口，记录版本和配置。对照空适配、实际调用最小功能、完整配置三次构建，避免未引用代码被裁剪后误报零开销。
2. 同时记录链接映射中的 `.text/.rodata/.data/.bss`、最终未压缩镜像字节、独立资源文件和实际装载区间。`.data` 有存储和运行两种成本；`.bss` 通常只占 RAM，以打包结果为准。
3. 峰值 RAM 按实际地址区间去重：驻留镜像、静态区、堆、各栈、DMA、图形和成像缓冲。池内对象不与整池重复相加；分别记录保留容量、并发高水位、剩余余量。未确认可用区或原厂占用时标为未知。
4. 每次决策记录：组件/版本、配置、基线、镜像差值、资源文件、静态 RAM 差值、栈/堆峰值、外部缓冲、测试场景、性能及取舍。最终组合再链接和实测一次，不把各单库估算相加当作验收值。
