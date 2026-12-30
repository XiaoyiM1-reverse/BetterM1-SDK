# Windows USBPcap 被动对照：同口、同线、同卡

目的：对照同一台 M1 **接线后开机（A）** 与 **开机后接线（B）** 的主机观测。两轮都用 Windows 通知区正常弹出，比较描述符、BOT 弹出及后续查询；这不是固件、驱动或控制器所有权试验。操作员手工执行下面的动作；此目录里的程序只读取落盘 PCAP 和 CSV，不启动抓包进程、不访问 USB、不发送控制请求或 SCSI 命令。

## 采集前

- 使用已安装 USBPcap 的 Wireshark、Python 3.10+、同一 Windows 主机。同一 M1/固件（记录版本或写 `unknown`）、可备份的非关键卡、同一线缆和同一个物理端口。不换卡，不打开盘符、不触发文件读写、不得强制卸载。Windows 自发的枚举、挂载与介质查询是待观测的流量，不是脚本发起的刺激。
- 关闭占用卡的应用，避免同一根集线器上其它设备产生私密流量；不要插拔无关设备。实验资产写在 `BetterM1-Labs` 仓库外，例如 `D:\BetterM1\usb-baseline-local\`。抓包可能包含序列号和文件系统数据，原件仅本地保存，勿提交或分享原始 PCAP。
- 预先记录日期、Windows/Wireshark/USBPcap 版本、相机/固件、卡容量或匿名标识、物理口与 USBPcap 根集线器、两轮的停留时长。Wireshark 的“捕获选项”只勾对应 `USBPcapN` 根集线器；如接口配置提供 `Capture from newly connected devices`，启用它，勿用设备地址预筛。无法确定对应根集线器时停止并注明，不盲抓全部。
- 点击 Wireshark 的 **开始** / 红色 **停止**；不运行 `USBPcapCMD`、`dumpcap` 或 `tshark` 的采集模式，不使用 shell 超时/杀进程。若 UI 报错、停止未完成或下轮仍显示活动捕获，先检查 UI 状态；不要自动重启或终止进程。每轮等待 Wireshark 返回非捕获状态再保存；“另存为”选 `pcap (libpcap)` 或纳秒 PCAP，保留全部帧。如已保存 PCAPNG，先保存原件，再另存真正的 PCAP；只改扩展名无效。若遇到无法转换的多链路 PCAPNG，不用它做本工具的回归。

## 用同一 Windows 时钟标注

在邻近的 PowerShell 窗口运行下面的代码；每轮先设不同的 `$log`（要求文件不存在）。`Mark` 只追加本地文本，不操控相机或 USB。时间是操作员记录时刻，不是实际硬件边沿。方便时由记录员独立记，或用 `*_before`/`*_after` 夹住动作；注明估计误差和不确定项，不按预期补填事件。记录 UTC，避免时区歧义；运行期间不要调整时钟。

```powershell
$log = 'D:\BetterM1\usb-baseline-local\A.csv' # B 轮改 B.csv；目录先建好
if (Test-Path -LiteralPath $log) { throw 'Select a fresh marker CSV' }
'time,action,note' | Set-Content -LiteralPath $log -Encoding utf8
function Mark([string]$action, [string]$note = '') {
  $time = [DateTime]::UtcNow.ToString('yyyy-MM-ddTHH:mm:ss.ffffffZ')
  '"{0}","{1}","{2}"' -f $time, $action.Replace('"','""'), $note.Replace('"','""') |
    Add-Content -LiteralPath $log -Encoding utf8
}
Mark 'precondition' 'OFF, cable out; note observed state and timing uncertainty'
```

|阶段|A：带线开机|B：开机后插线|
|---|---|---|
|初态|OFF、线未接、同卡；在 Wireshark 点开始，记 `capture_started`，等约 5 s|相同；前一轮 USB 已断开并关机，完全停止上一轮采集后再开始|
|第一动作|接线，记 `plug_before` / `plug_after`|拨至 ON，记 `on_before` / `on_after`|
|第二动作|第二动作前等待约 10 s，拨至 ON，记 `on_before` / `on_after`|同样等待约 10 s（记录是否已可见取景，不为达成预期补动作），接线，记 `plug_before` / `plug_after`|
|静置|第二动作后观察约 30 s；如目视见盘符出现，记 `volume_visible`，不打开盘符|同左|
|主机正常弹出|核对确为 M1，从 Windows 通知区弹出，记 `eject_before`，随后根据实际记 `eject_ui_success` 或 `eject_ui_failure`；停留至少 30 s 观察后续被动流量|同左|
|拔线与停止|仅在 Windows 弹出成功后拔线，记 `unplug_before` / `unplug_after`，可另记相机可见状态；等约 10 s 后用 UI 停止，记 `capture_stopped`，存为 `A.pcap`|同左，存为 `B.pcap`|

若窗口内未出现目标卷、弹出不可用/失败、设备异常或卡仍被占用，不强拔、不做块读写挑战。记录 `abort` 与原因并停止采集；数据保留，不把该轮当成完整对照，不继续在原状态上跑另一轮。A/B 各一轮只能报告关联，不能排除先后顺序、Windows 缓存或设备状态差异；需要时另做新一组反序对照并留新文件名。

## 离线判读

在 `D:\BetterM1` 执行（仅 stdout；自行重定向 JSON 到仓库外）：

```powershell
python -B BetterM1-Labs/tools/usb_baseline/analyze.py usb-baseline-local/A.pcap usb-baseline-local/B.pcap --markers usb-baseline-local/A.csv --markers usb-baseline-local/B.csv
python -B BetterM1-Labs/tools/usb_baseline/analyze.py M1-USB-baseline-20261229-141649.pcap
python -B -m unittest discover -s BetterM1-Labs/tools/usb_baseline -v
```

- 每份报告独立：先核对 `frames`、`truncated`、`timestamps_out_of_order` 和时标覆盖。动作估时附近无帧、落在首末帧外（尤其空闲的开头/结尾）都可能正常；`nearby_observations` 只列 ±10 s 的偏差，不代表自动归因，邻近普通帧也不代表目标设备。
- 按动作夹窗分别列 `descriptor_request` / `device_descriptor`、VID:PID、完整配置响应帧、`descriptor_hex`、接口类码与 Bulk 端点。出现多响应就逐条列，区分相同 PID 重读和 PID 变化；地址复用或长静默不等于断开或同一物理会话。没有完整配对描述符记作“未捕获到”，不推断不存在或未枚举。当前只支持设备描述符锚点之后的配置及 BOT；多配置导致端点不唯一时不做 BOT 推断。
- 比较 `ejects` 的 CBW/CSW、`post_eject_no_medium` 的失败查询与紧随 Sense、`transport_errors`、`incomplete_bot` 和 `observed_block_commands_after_eject`。空 `ejects` 不是弹出失败；`status=0` 是 BOT 成功，不是卡写回或卷卸载凭据；`02/3A/00` 是逻辑无介质，不证明拔卡。块读写计数只涵盖已识别的 READ/WRITE(6/10/12/16) CBW，不表示硬件确实读写或其它块命令均无。个别 IN 数据阶段 STALL 后仍可能有有效 CSW；二者分开记录。
- USBPcap 是 Windows 主机侧视角，不确认物理动作、PHY、USB/SD DMA/IRQ 停止或控制器转移。本实验不据此移交控制器、不声称写回完毕、不证明原厂重挂，不测试绕开被动观测的请求。数据不足的结论写“未证实”。

### 本地旧抓包的回归标尺（无动作 CSV）

与工作区 `workbench/docs/boot04/usb_enumeration_baseline.md`、`workbench/docs/boot04/usb_eject_spec.md` 对照。本地旧原件 SHA-256 `892374e1ed6ab4e427d770cc9335c8d3eb39af40c72b3a0ed5eb192b30cff816`；1780 帧，80 帧截短。总线 4 / 地址 3，设备描述符响应 2 (`2DBD:0001`) 和 926 (`2DBD:012E`)，完整配置响应 6/930，配置字节相同，接口 `08/06/50`，端点 `01` OUT / `82` IN。第一段 589→592 弹出 CSW，首个 `02/3A/00` 在 600，合计 28 次；弹出后未识别到 READ/WRITE；921 TUR 无有效 CSW，924 观察到 `0xC0000011`，不能定作物理拔线。第二段首个块读 CBW 在 1095。两段没有同步时标，无法分别归入 A/B。
