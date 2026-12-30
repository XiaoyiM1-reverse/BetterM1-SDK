# P1-A：ARM926 离线轮换与差分

在 BetterM1-Labs 仓库根目录运行，需 Python、Unicorn、GNU Arm Embedded 工具链（`nm`、`objcopy`）、并列的 BetterM1-SDK 和 YILoader 源码。预先以同一组最终 ELF 生成 `yl_sd`。以下为 PowerShell 示例，`$build` 和 `$trusted` 指向实际构建目录和生成白名单的三个输入，报告父目录应已存在：

```powershell
$build = 'modules/p1a_model/build/final'
$trusted = "$build/trusted"
$loader = "$build/platform/hosted_f2"
python -B modules/p1a_model/check.py --loader "$loader/M1PLUS.BIN" --elf "$loader/YILoader.elf" --hello "$trusted/HELLO.ELF" --timer "$trusted/TIMER.ELF" --logger "$trusted/LOGGER.ELF" --report "$build/report.json"
```

默认从 `out/monitor/c58676e4` 读归档的 MON-01 基线；可用 `--baseline DIR` 提供其副本。目录需含 `M1PLUS.BIN`、`loader.elf`、`TEST.ELF`、`MANIFEST.json`。脚本核对固定 SHA-256、PLUS 校验和及 ELF 导出字节，实际执行旧 `check_monitor.verify` 并比对双速记录，非重放旧 JSON。缺失归档或禁用 Python 断言将终止。仅在全部检查通过后生成报告，运行前请选新报告路径。

- `calls`：同一个 Unicorn 实例内依次执行 10 轮 Hello → Timer → Logger，共 30 次真实 `d_fat_run`。每轮切换 FAT32 卷视图（奇数轮 superfloppy/FS、偶数轮 MBR/HS）。测试夹具复位报告区、媒体容量和 USB 模型，不重装加载器，不替 ARM 清空应用内存。检查加载段、BSS、入口 SP、三处护栏、返回状态、r4–r11/SP、处理器模式和 SD 释放。Logger 另由 `p1a_usb/logger_bus.py` 校验 HELLO、PING 和 1000 条日志及汇总。
- `cases`：另执行单次 OEM task 收尾和对照，正常组在上述 30 次之后，其他组独立启动。按 `result` 与 `entered` 对比旧版，释放异常比对报告抑制；返回码、文件长度和读取次数随应用与校验流程而变，非等值要求。`bad_crc` 沿用旧模型名称，新版在 SHA-256 白名单处即终止。
- `faults`：空文件、超大长度、空卷、Logger FAT 链提前结束以及四种等长 Hello 变异。变异只验证白名单拒收，不代表已进入 SDK 格式解析器。

此模型从托管任务层切入；地址别名可见性通过内存复制模拟，不验证真实 CP15 缓存、上电、物理 USB/SD 或实际时间。30 次调用是模型复用同一进程内存，并非固件新增常驻重启循环。无硬件操作。
