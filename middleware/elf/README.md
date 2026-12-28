# ELF32 隔离装载

启用 `BETTERM1_ELF`，链接 `BetterM1::ELF` 并包含 `elf_loader.h`。通用解析、布局检查与复制不依赖 BSP 或 FatFs；文件来源、地址策略和启动交接由加载器负责。

`elf_loader.c` 是无 libc、无动态分配的 C11 实现。地址白名单、别名和保留区由调用方传入；本模块只写调用方提供的**隔离模拟 RAM**。不读取真实卡、不把 ELF 地址转为指针、不执行入口，不建立缓存或 CPU 交接状态。这里的模型地址不是实机内存地图。

## 调用约定

1. `struct yi_elf_reader` 提供 ELF 的有效字节长度和按偏移精确读取的回调。文件回调可先执行 `f_lseek` 再 `f_read`，仅在两者成功且实际字节数等于请求量时返回 0；须检查文件长度能放入 `uint32_t`，并使用受支持的上限。固定 LBA 路径先填写 `struct yi_elf_lba`（起始 512 B LBA、连续区域扇区数、精确 ELF 长度），再调用 `yi_elf_lba_reader`；末扇区填充不计入文件。固定 LBA 上下文含 512 B 缓冲区，由调用方拥有且不应并发复用。
2. 调用方从独立来源提供整个 ELF 的 CRC-32/ISO-HDLC（与 Python `zlib.crc32` 一致）。CRC 用于检测意外损坏，不是签名。输入须在一次 `yi_elf_plan` 或 `yi_elf_load` 调用期间保持一致；不要同时写入背后的文件或扇区。
3. `allowed` 和 `reserved` 使用规范地址，`aliases` 声明别名窗口到规范窗口的一对一映射。不允许别名窗口与规范白名单或其他别名窗口重叠；保留区先归一化再传入。对每个 `PT_LOAD`，`p_vaddr` 与 `p_paddr` 的整个跨度必须分别映射到同一段规范 RAM。`p_paddr == 0` 是地址零，不代表「缺省」。
4. `yi_elf_plan` 只检查和报告；`yi_elf_load` 重新检查 CRC 和计划，并在首次写入前验证 RAM 覆盖全部段。文件部分精确复制，尾部清零，间隙不改动。后续复制读取失败时模拟 RAM 可能已部分修改，应丢弃结果；只有 `YI_ELF_OK` 时计划有效。`entry` 保留 ARM/Thumb 状态位，`entry_address` 是去除状态位的规范地址。

接受小端 ELF32、`EM_ARM`、EABI5、`ET_EXEC`，浮点 ABI 允许未标记或软浮点。仅装载程序头里的 `PT_LOAD`；允许忽略已知静态元数据程序头（`PT_NULL`、`PT_NOTE`、`PT_PHDR`、`PT_ARM_EXIDX`、`PT_GNU_STACK`），其余一律判为不支持，包括动态链接、解释器和 TLS。入口必须覆盖可执行段中完整的 ARM 指令字或至少一个 Thumb 半字。加载器不反汇编，更细的 CPU 指令级兼容性由可信构建链和产物检查保证。

上限：32 MiB 输入、32 个程序头、16 个非空加载段。计划结构由调用方持有；栈预算需计入读取回调及其下层依赖。

## 主机验证

从 BetterM1-SDK 根目录独立构建，使用默认原生编译器。省略 `YI_ELF_TEST_MAIN` 时仅运行合成用例。集成构建时，顶层在引入本目录前启用 CTest；交叉编译或 `BUILD_TESTING=OFF` 时只构建库。

```sh
cmake -S middleware/elf -B out/elf-host -DYI_ELF_TEST_MAIN=/absolute/path/to/MAIN.ELF
cmake --build out/elf-host --config Release
ctest --test-dir out/elf-host -C Release --output-on-failure
```

使用普通文件和固定 LBA 两条路径装载同一份真实 BetterM1-Firmware 构建，逐字节检查加载段、数据、BSS 和间隙哨兵。合成用例覆盖坏头、截断与整数边界、CRC 与 I/O 故障、文件偏移、地址别名、重叠与保留区域、ARM/Thumb 入口、RAM 不足及 LBA 跨扇区读取。
