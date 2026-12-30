# 预留扇区读回与中断状态检查（3.2-f2）

此模式会写卡。先备份专用 FAT32 卡，按 `MANIFEST.json` 核对 `sector_count`、`reference_lba`、`log_lba`。`LC2RSV.BIN` 必须仍在绑定位置，长度 1024 字节，首扇区匹配 `reference_sha256`，第二扇区全零。位置或内容不明时停止。

备份旧模块和报告，只替换根目录 `M1PLUS.BIN`。安全弹出，关机插卡，拔 USB，关闭无线。取景稳定后半按松开一次，静置至少 15 秒，确认写卡结束后正常关机。无提示音。保留 `LC2RW5.BIN` 和 `LC2RSV.BIN`。异常或缺报告时停止，不重试。

模块临时开启时钟，参考匹配、预留区全零才尝试 `CMD24` 写第二扇区并读回。宿主另存结果。`0x112`、`0x113`、`0x114` 分别表示 SIGNAL 未清、ENABLE 缺位、STATUS 非零。写前快照不代表恢复通过。

```powershell
$tag = (Get-Content -Raw .\MANIFEST.json | ConvertFrom-Json).tag
python .\decode_lab2c_rtos.py .\LC2RW5.BIN --kind post --tag $tag
python .\decode_lab2c_rtos.py .\LC2RSV.BIN --tag $tag
```
