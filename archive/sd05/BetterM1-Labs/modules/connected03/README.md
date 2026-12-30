# CONNECTED-03：单会话双目标离线回归

### Alpha 3：单槽及写保护介质

```powershell
cmake -S modules/online02/virtual -B out/virtual03 -G 'Visual Studio 17 2022' -A x64 -DVIRTUAL_SINGLE03=ON
cmake --build out/virtual03 --config Release
python -B modules/connected03/check_connected.py out/virtual03/Release/virtual02.dll --single --readonly
```

`--readonly` 先由准备客户端写入固定 TIMER，卸载后模拟移除和重插，再启用块设备写保护。随后正式客户端只握手一次，通过同一模拟端口上传 RAM HELLO，读取预置 SD TIMER，分别在独立 ARM 模型核对 42 和 3。拒绝 SD 更新并复查零写入；不是实卡独占或设备端连续执行证明。`--single` 下取消后 RAM 数据失效，须重新上传。保留以下旧双槽读写对照。

在 BetterM1-Labs 根目录运行。依赖及虚拟库构建见 [ONLINE-02](../online02/README.md#fat32-重挂对照)。用当前源码构建与 Python 同架构的库后执行：

```powershell
python -B modules/connected03/check_connected.py out/virtual02/Release/virtual02.dll | Set-Content -Encoding ascii out/connected03.jsonl
if ($LASTEXITCODE) { throw 'CONNECTED-03 failed' }
```

脚本输出 ASCII 转义的 JSON，去掉管道即可直接看 JSONL。成功须退出码为 0 且末行 `event=pass`、`clean_unmount=true`。首行记录动态库 SHA-256；`seq` 是当前已发出的最后一个请求序号，不是日志行号。

- 一个 `Client`、一个 `Wire`、同一 C 库实例，挂载一次、仅一次 YL02 握手。先上传 RAM HELLO 和虚拟 FAT32 SD TIMER，客户端各自自动校验；两次上传完成后再分别下载，比对原始字节。
- `arm_verified` 记录回读长度、SHA-256 和通过断言的 ARM926 返回值（1164 B → 42、1216 B → 3）。沿用 ONLINE-02 固定 RC1 清单，LOGGER 仅用于清单生成。每个回读副本末字节翻转一位后须被装载器拦下且装载槽未变。
- 两个目标分别尝试用另一个样本覆盖；首块应答后取消，检查 CANCEL 及旧内容。最终卸载检查脏块。整个流程只用现有传输命令，ARM 仿真独立于 C 接收端，不打开串口或物理 SD，也不验证断电持久性。
