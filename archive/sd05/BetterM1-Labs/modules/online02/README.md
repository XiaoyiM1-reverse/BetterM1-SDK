# ONLINE-02：离线跨仓 RAM 与虚拟 SD 回归

在 `BetterM1-Labs` 根目录运行：

```sh
python -B modules/online02/check_online.py
```

依赖 Python 3、Unicorn 2.1、PATH 内的 `arm-none-eabi-{gcc,nm,objcopy}`，以及同级的 `YILink`、`YILoader`、`BetterM1-SDK` 源码。样本取自 `YILoader/out/YILoader-P1A-0.1-rc1.zip`，缺失时读取 `YILoader/out/p1a-rc/experiments/`；三份 ELF 均先核对固定大小和 SHA-256。LOGGER 仅参与生成三项可信清单。编译产物在本目录的临时子目录中自动清理。

1. 实际 `transfer.Client` 通过串口替身发送请求；每个字节送入 ARM926 上的 `yl_stream_byte`、`yl_frame_feed` 和 `yl_request`，应答每次最多读 7 字节。使用 C 默认 RAM 双槽，不接 SD。测试只用 1164 B / 1216 B，不验证最大容量。
2. 同一接收端先后上传 Hello、Timer 并逐字节比对回读。另一个 ARM926 实例复用 `loader/test_image.py` 的编译入口，运行 `yi_image_load` 和 SDK ELF 代码。核验两段后把高地址装载槽的 RX 内容复制到低地址执行视图，检查返回值 42、3 和栈平衡。对回读副本翻转一位后，装载器须报告未受信任且未写槽。
3. 分块取消、数据变更但帧 CRC 正确、第二块中途断线均发生在提交前，旧 Hello 应保留；重连后再上传 Timer。若 FINISH 已成功而应答丢失，则客户端报错且不重放，重连回读应得到新 Timer。

模拟的是传输、回读和独立可信装载，不是设备自动运行上传文件。仿真内存布局、地址别名快照和指令上限只用于主机回归，不代表实机 RAM 预算、缓存一致性、串口时序、功耗或断电持久性；不打开物理串口、不写卡。

## FAT32 重挂对照

在 Labs 根目录，使用与 Python 同架构的 MSVC：

```powershell
cmake -S modules/online02/virtual -B out/virtual02 -G 'Visual Studio 17 2022' -A x64
cmake --build out/virtual02 --config Release
$env:TMP=$env:TEMP=$env:TMPDIR=(Resolve-Path out/virtual02).Path
python -B modules/online02/check_sd.py out/virtual02/Release/virtual02.dll
```

客户端发送完整帧，主机动态库运行字节解析器、YL02、DevFS、FatFs 和虚拟块设备。每份文件提交后先卸载，检查无脏块，再模拟介质移除及插回，重新挂载后从新客户端逐字节回读。Hello 和 Timer 另交 ARM 模型验证返回 42 和 3；LOGGER 仅核对 41148 B，不执行。此项独立于仅支持 RAM 的相机候选。
