# YILink 0.2.0a4 · BetterM1 开发工具

### 一次连接综合验收

使用已验证的 RAM4 镜像，新会话开始前关闭占用串口的程序。开发工作区执行 `pwsh -File .\Run-Combined.ps1`，90 秒内等待唯一设备。自动驻留约 300 秒、8192/32 B 覆盖及独立回读、继续/步进/步进/继续，最后从同一份 JSONL 复核。仅覆盖现有镜像支持的功能。无需手工开始驻留，也不要同时打开 GUI 调试。输出 `combined-*.jsonl` 可导入「会话验收」。真实 SD、外部 ELF 执行及宿主恢复不在通过标志内。

RAM4 候选使用 [独立清单](src/yilink/resident04.json)。检查点面板仅在识别构建 0x04000001 后开放驻留。在新会话点 0、未上传文件时点击「开始驻留」，保持连接 300 秒。每轮 32 页，每页 256 B。记录实测轮数；不是 64 KiB 整槽验证。通过后继续 DBG2 步进。面板「保存 JSONL」保存状态变化与驻留记录；中央「会话验收」导入的是下方自动验收或 connected03 模型日志，不是面板时间线。

### 单串口验收

限定 3.2-f2 单文件候选。关闭其他串口客户端，确认设备与本地镜像一致（设备端沿用 DBG2，不提供镜像认证）。在枚举后 30 秒内运行：

```powershell
.\.venv\Scripts\python.exe -m yilink.acceptance --execute --image ..\BetterM1-Labs\out\single03\M1PLUS.BIN --log .\single03-run01.jsonl --hold 300
```

日志必须为新路径。启动暂停 300 秒，自动覆盖 RAM 数据槽（8192 字节后 32 字节），分别独立回读；同一串口继续、步进两次、继续，核对 sum 从 0 到 1/3/6、DONE 和返回值 0。仅新启动的点 0 可测。不会访问 SD 或执行所传数据。`application_pass` 不是宿主恢复证明，应另记 USB 断开和取景恢复情况。异常后不自动重发。

Alpha 3 的「运行状态」可打开 384 B MEM-L1 与 YMLR v1 模拟报告，独立重算最终轮页 CRC。单文件候选见 [single03](src/yilink/single03.json)，不加载外部 ELF，RAM 单槽 8192 B，开始新上传即失效旧内容。沿用 DBG2 身份，需离线核对，不据握手推断槽容量。

Alpha 2 使用 [DBG2 配对清单](src/yilink/debug02.json)。打开「检查点」而非 RC1 观察。串口独占；保持 DTR 不设会话总时限，失联 30 秒退出。F10 逐检查点（非指令）步进，观察 sum=1/3/6；F5 继续，Shift+F5 请求结束。完成返回码和加载器恢复须分开判定。程序不执行上传的内容，快照差分限已保存报告。

## Alpha 1 与 RC1

预览版增加 YL02 独立串口传输、状态快照和异常定位。RC1 LOGGER 仅用观察模式。预览包加载器与接收程序分别按 [preview.json](src/yilink/preview.json) 核对，YL02 握手不证明固件身份。仅在 3.2-f2 测试环境使用；RAM 双槽各 4096 字节，数据仅在本次会话内，断开串口取消未完成事务。接收器仍保留 120 秒与轮询上限，未绑定 SD，不执行上传内容。SD 事务仅在虚拟 FAT32 上验证。实际部署、真机传输和控制权交接尚待验证。后文为原有 RC1 兼容路径。

[设计及路线](docs/ARCHITECTURE.md) · [兼容锁](src/yilink/rc1.json) · [加载器](https://github.com/XiaoyiM1-reverse/YILoader)

## 安装与启动

Windows，CPython 3.12，仓库根目录执行：

```powershell
uv venv --python 3.12 .venv
uv pip install -e .
.\.venv\Scripts\python.exe -m yilink
```

也可在独立虚拟环境用 `python -m pip install .`。Linux 使用相同包和 `python -m yilink`。离线回归：`python -m unittest discover -s tests -v`。历史报告、ELF 发布包不随工程分发；缺少时跳过对应样本测试。

## 设备及操作

1. 选择离线加载器校验。版本锁对应 YILoader 0.1.0-rc.1 / YL v1 / 3.2-f2。核对已下载的发布文件和清单：`python -m yilink.compat M1PLUS.BIN --manifest rc1.json`。只接受指定长度和摘要，拒绝同名替换。升级须同步两仓清单、软件包版本和测试，不使用 latest。
2. 使用现有 RC1 LOGGER 实验。点击观察后等待唯一 FFFE:0CDC（允许已经接入，60 秒内，关闭其他串口软件）。打开 DTR，发送 HELLO，115 秒内校验 LOGGER 应答、1000 条日志及结束记录。停止观察不会停止相机程序。重连时重新发起观察。
3. 数据收齐后关闭串口、继续计时至设备移除或用户停止。日志保存在应用本地数据目录的 logs 下，可载入历史 JSONL 和 512 B 报告。请人工核对是否同一次实验。串口移除不证明相机已返回，也不证明正在使用的加载器版本。
4. 镜像页查看 ELF 段、预算、摘要和符号（已剥离的镜像无符号）。文件页仅复制到电脑本地模拟目录并回读验证，不访问相机文件系统。
