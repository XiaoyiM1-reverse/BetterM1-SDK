# Monitor 固定模块离线回归

从包含 BetterM1-Labs、BetterM1-SDK 和 YILoader 的父目录运行：

```powershell
python -B BetterM1-Labs/modules/monitor_modules/check_modules.py
```

实测 Windows Arm GNU Toolchain 15.2.Rel1 (Build arm-15.86) 15.2.1，Python + Unicorn 2.1.4。PATH 需包含 arm-none-eabi-gcc 和 arm-none-eabi-objcopy。脚本在本目录临时构建并清理；无参数，禁止关闭断言。三个完整 ELF 的 SHA-256 在脚本内按名称固定，工具链或源码变化导致摘要不符时停止，需重新审查产物。CRC32 只用于加载器校验。信任本地源码、构建工具和测试环境；未实现设备端鉴权或隔离。

复用 ../elf 的 module_entry.c、runner.c、invoke.S、module.ld，链接真实 YILoader module_loader 和 SDK ELF、log。先验证未知名称、错配、截断、追加和改单字节均被阻止。随后一个 ARM926 模型反复使用同一 20 KiB 槽，前 16 KiB 为段空间，后 4 KiB 含首尾各 32 字节栈保护。仅清除模拟器翻译缓存，不在调用间主动擦除槽；模块自检 .data 初值和 .bss 清零后会修改数据。

每轮依次运行 hello（42 / hello）、timer（固定模拟时刻 7 减截止值 4，返回 3 / timer）、memory（64 个 32 位字写读求和 6112 / memok）。检查入口和运行中模块 SP、两端保护、返回 PC/SP、R4–R11、加载状态及返回区内容。10 轮结束预期 `PASS: 30 ARM926 invocations in one slot`。仅离线验证，不测真实计时、板端缓存同步、功耗或外设；无 USB、SD 或硬件提交。
