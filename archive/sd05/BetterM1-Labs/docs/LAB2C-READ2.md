# 带前置报告的单扇区读取格式（3.2-f2）

本说明仅适用于已有 `LC2R2PRE.BIN` 和 `LC2RD2.BIN` 的兼容格式。前者标记读取前的检查点，后者记录结果。当前 `--stage read` 构建生成的是 `LC2RD3.BIN`，不生成前置报告。解码时使用生成相应模块的清单。

硬件计数范围为 `[1200, 48000)`，轮询上限为 20000 次；宿主 tick 仅记录。门控、卡状态符合条件才读取绑定的参考扇区一次，逐字节核对 512 字节并检查恢复。读取路径不发写命令，宿主文件服务仍写报告。只有前置报告时，恢复状态未知；模型不证明硬件独占。

```powershell
$tag = (Get-Content -Raw .\MANIFEST.json | ConvertFrom-Json).tag
python .\decode_lab2c_rtos.py .\LC2RD2.BIN --kind post --tag $tag
```
