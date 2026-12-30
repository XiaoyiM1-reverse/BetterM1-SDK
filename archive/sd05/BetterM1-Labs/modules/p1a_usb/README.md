# P1-A USB：三层离线验证

仅主机测试，不生成上卡包。下列 PowerShell 命令从三个并列仓库的父目录执行。SDK 源码基线 `5a34f5dddcf6dd92bf208eed493ea90259cbea55`；保留原 YILink 脚本和测试。

## 1. 两套 CDC 状态，共用一个虚拟控制器

```powershell
$u = 'BetterM1-Labs/modules/p1a_usb'
cmake -S $u -B $u/build
cmake --build $u/build --config Debug
ctest --test-dir $u/build -C Debug -V
```

MSVC 19.44，测试代码 `/W4 /WX`。monitor、logger 两个动态库分别静态链接 SDK CDC、TinyUSB、USB BSP；检查入口地址不同。两者绑定同一个 SDK USBModel，总线只初始化一次。测试仲裁器要求旧 owner 停止成功、软断连、所有 FIFO 空闲、无模型故障才交接；这是测试侧约束，并非 SDK 跨镜像互斥保证。

10 次 Monitor → Logger → Monitor，逐次执行复位、地址、配置、DTR、双向序号收发。停机前故意保留未读 RX 和未确认 TX，下一实例检查旧数据未泄漏。另注入 DMA stop_blocked：必须保留旧 owner，下一方尝试接管时寄存器写入数不变；解除注入并由原 owner 重试停止。发送悬挂 101 ms（超时 100 ms）后必须断开且未清理前禁止交接。最终复测通信与停机。

实跑：`roundtrips=10 blocked_stop=isolated tx_timeout=isolated prepares=184 invalidates=69 faults=0`。此处为通用寄存器模型（FFFF:0001），非 FOTG210 实硅，也非两个 ARM 固件直接交接。

## 2. ARM926 Logger 联调

先按 `modules/p1a_model` 构建，使用已有 Unicorn 环境，启用 Python 断言：

```powershell
Push-Location BetterM1-Labs/modules/p1a_model
$b = 'build/final'
python -B -u check.py --loader $b/platform/hosted_f2/M1PLUS.BIN --elf $b/platform/hosted_f2/YILoader.elf --hello $b/trusted/hello.elf --timer $b/trusted/timer.elf --logger $b/trusted/LOGGER.ELF --report ../p1a_usb/build/usb.json
Pop-Location
```

`logger_bus.setup(m,released,case)` 返回一次性 `report()`。复用已有 hosted 门控、EP0、DMA 地址/方向、IRQ 与 YL CRC 检查。EP0 沿用 Echo 600 轮限制，DTR 后保持 bulk 就绪、无额外总线事件，另限 30000 轮；收齐响应及结束帧才快进退出时限，结束后卸载钩子和 MMIO。此层复用加载器，但每次新建外设模型；与第 1 层的同总线不同。

冻结 LOGGER SHA256 `4c8d9066aabbf3dab35ab36c5aacfec82ae021979931ca59dc20346500949461`。同加载器 30 次调用，11 项差分、8 项额外错误输入通过。LOGGER 的 64/512 B 各 5 次，每次 HELLO=LOGGER、128 B PING 原样返回、session=1 序号 1–1000 连续、1001 为 done=1000 dropped=0，设备 RX 152 B / TX 41104 B，轮询 1976/1040，返回 0，时钟、分支和 DCD 停止状态检查通过。

## 3. PC 自动重连

```powershell
Push-Location YILoader/tools/yilink
python -B reconnect.py
python -B -m unittest -v reconnect_test test_yilink
Pop-Location
```

默认 dry-run；仅显式 `--execute` 打开串口（本轮未用）。单次观察要求开始时恰有一个 FFFE:0CDC，旧句柄应已关闭。先等旧端口消失，之后每 50 ms 查找，允许同名或改号，重试暂时忙的端口。身份由 `--identity LOGGER` 或 `--identity MON-01` 指定。用原编码器与新解码器实例发送 HELLO 和随机 16 B PING；接收并记录交错异步帧。成功后关闭，非持续日志收集工具。多设备、打开过程中候选变动、身份/CRC/回显不符或超时均失败。若同名移除事件短到未被采样则报超时，不猜测交接成功。

原 11 项和新增 4 项通过。10 次虚拟时钟同名/改号交替，从首次观察到消失算起，枚举 250 ms、打开并置 DTR 350 ms、HELLO 370 ms、PING 完成 390 ms。该值是注入时序的断言，不是 Windows PnP 实测、时延承诺或整机验收。未接硬件，未测功耗、RAM 实际高水位和物理 DMA 尾延迟。
