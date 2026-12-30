# BMCR v1 — 离线异常现场

`BetterM1::Crash` 只负责将**已经保存**的 ARM926 异常帧写入调用方的独占 RAM。
不安装异常向量，不设置看门狗，不操作 USB/SD，不承诺复位后保留数据。
调用方在启动时注入实际部署 ELF 整文件 SHA-256 的 32 字节原值与本次运行的
uint32 Session ID，清零记录槽。不要把散列回填进同一 ELF，也不要用调试版文件散列代替。

异常入口应先保存被中断上下文，确保异常栈可用并防止重入，随后调用
`bm_crash_capture(&slot, &identity, &frame)`。`pc` 是异常指令地址而非异常模式 LR，
`lr/sp` 是原模式寄存器，`cpsr` 取异常前状态；无适用的 FSR/FAR 时填零。
首次成功返回 1；无效参数、未识别类型和已占用槽返回 0。首字节最后提交，
`volatile` 不替代互斥、缓存同步或掉电保护。仅在写者停止后导出原始 80 字节。

| 偏移 | 小端字段 |
|---|---|
| 0 | `BMCR`；偏移 4、6 分别为 uint16 版本 1 和长度 80 |
| 8 | Build ID（32 字节） |
| 40 | uint32 Session ID、类型（1 未定义指令、2 预取中止、3 数据中止） |
| 48 | uint32 PC、LR、SP、CPSR、FSR、FAR |
| 72 | uint32 保留零，随后为字节 `[4,76)` 的 CRC-32/ISO-HDLC |

YILink 离线异常面板输入记录、部署 ELF、同装载段且含 DWARF 的调试 ELF、
独立保存的十进制 Session ID。只有身份匹配且入口、各 PT_LOAD 的 VA/PA、权限、
内存长度及装载字节一致才映射 PC；文件偏移、节表及非装载调试信息允许不同。
使用可信的同次构建调试文件：段比对本身不认证调试节。没有源码行时不推测附近行。

ARM GCC 15.2.1 `-Os -mcpu=arm926ej-s -marm -ffreestanding` 实测记录器对象
text 400 B，data/bss 0 B，无外部依赖。调用方记录槽 80 B、身份 36 B、输入帧 28 B。
无常驻任务、无堆，CRC 固定 576 次位迭代；板上时延、功耗及真实向量入口尚未测量。

```powershell
# 在 SDK 根目录：ARM GNU 工具在 PATH，Python 环境安装 Unicorn 2
python services/crash/tests/check_arm.py
# 或使用宿主 C11 工具链
cmake -S services/crash -B out/crash -DBUILD_TESTING=ON
cmake --build out/crash --config Debug
ctest --test-dir out/crash -C Debug --output-on-failure
# 在 YILink 根目录：使用项目虚拟环境；ARM GNU 工具缺席时 DWARF 集成测试跳过
$env:PYTHONPATH='src'
.venv/Scripts/python -m unittest discover -s tests -p test_crash.py -v
```
