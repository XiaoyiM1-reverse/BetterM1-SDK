# BetterM1-SDK 组件选型、开发路线与资源预算

SDK 面向 ARM926EJ-S，默认采用裸机架构。本文区分现有接口、后续验收要求和候选组件。构建目标与依赖关系见[目录规范](SDK_STRUCTURE.md)。

## 1. 边界与开发方式

原厂共存与独立运行共用 SDK，分别定义 RAM、外设和中断的所有权。宿主版本适配、启动交接与应用策略由调用方负责。板级库不依赖文件系统、USB、GUI 或 RTOS。

模块规格应列出公开参考版本、接口约束、适用配置、未知项与验收条件。主机模型、交叉链接和硬件验收分别评估；外设归属未确定时保持禁用。

第三方源码尽量原样保留，固定版本、来源、校验值、许可、补丁和启用配置。按实际纳入的子目录核查分发条件。架构参考不等于源码依赖，主机工具不进入相机镜像。

## 2. 开发路线与验收条件

### 现有组件

| 组件 | 支持范围与限制 |
|---|---|
| BSP 与 Storage | [SD 轮询](M1_SD.md)、[单扇区探针](SD_PROBE.md)、[独占准入接口](M1_SD_OWNER.md)及块设备读写、同步、状态和容量。连续扇区请求与原生多块命令是不同能力。实板独占后端尚未实现。 |
| [FatFs](../middleware/fatfs/README.md) | R0.16，单盘、512 B 扇区、32 位 LBA、8.3 短名。默认编译读写接口；引导配置可用 `BETTERM1_FATFS_READONLY=ON` 移除写接口。构建选项不授予卷写权限。 |
| [ELF](../middleware/elf/README.md) | 小端 ARM ELF32、EABI5、`ET_EXEC`。校验整文件 CRC-32、地址窗口、别名、保留区、段重叠与入口。上限为 32 MiB 输入、32 个程序头、16 个非空加载段。仅向调用方提供的隔离 RAM 复制并补零，不执行入口。CRC 用于检测损坏，不验证来源。 |
| [Log](../services/log/README.md) | 单生产者、非阻塞字节写入，默认 256 B 环形缓冲，可用 255 B。空间不足时整次丢弃并计数。主循环排空，调用方负责并发串行化。EasyLogger 为独立可选格式化层，ARM 版本需要 libc。 |

### 存储与装载要求

1. **块设备。** 以 CMD17/CMD24 轮询为基线，检查 LBA 溢出、跨扇区完整性、部分失败、超时与恢复。区分借用已初始化设备和冷初始化。`CTRL_SYNC` 成功须表示写入已完成。
2. **文件系统。** `diskio` 独立于核心库。先验证只读挂载、目录、定位与异常介质，再在卷独占条件下验证创建、写入、同步、关闭与重挂载读回。原始扇区可写不代表可与宿主共享 FAT 写访问。
3. **装载。** 固定 LBA 通过 `yi_elf_lba_reader` 读取；文件路径由调用方通过 FatFs 提供精确读取回调。两者共用 `yi_elf_plan` 和 `yi_elf_load`。输入在调用期间保持稳定，装载失败时丢弃输出。目标内存规划、缓存维护和 CPU 交接由启动程序负责。
4. **性能。** 按需评估 CMD18/CMD25、CMD12 停止与故障恢复，再评估外部 DMA1。比较吞吐、首块延迟、CPU 忙时、非对齐缓冲和错误率。确认 DMA 停止后方可回退 PIO；4 位总线与时钟提速分别验收。

### 平台与后续组件验收

| 阶段 | 范围 | 验收条件 |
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
| USB | [TinyUSB](https://github.com/hathach/tinyusb) 与 [CherryUSB](https://github.com/cherry-embedded/CherryUSB) 同配置择一 | 按 [DCD 移植要求](USB_DCD.md)核对 IP、PHY、端点、DMA 和缓存。USBX 备用；MSC、HID、Vendor、DFU、UVC、音频逐项启用。PTP/MTP 单独评估；主机端 libusb、libgphoto2 |
| 调度 | 裸机优先，保留 OS 抽象 | FreeRTOS Kernel、RT-Thread、ThreadX 比较 ARMv5 移植、异常返回、节拍及任务栈；NuttX 作完整系统备选 |
| 显示 | [LVGL](https://github.com/lvgl/lvgl) 局部刷新、裁剪字体，优先独立 OSD 层 | 先确认硬件图层；FreeType、ThorVG 按需，Nuklear 备用，Dear ImGui 偏主机调试。实时视频避免经 GUI 全帧复制 |
| 图像 | 硬件 JPEG 优先，TJpgDec 缩略图，libjpeg-turbo 备选 | ARM9 无 NEON，实测吞吐；LibRaw、RawSpeed、ExifTool、Exiv2、OpenCV、darktable、RawTherapee 主要用于 PC 验证 |
| 诊断与工具 | `BetterM1::Log`，按需启用 `BetterM1::EasyLogger` | nanoprintf 为精简格式化候选；命令行可评估 letter-shell。保留 CTest，按需评估 Unity/Ceedling、Kconfiglib、Doxygen、Sphinx |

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
