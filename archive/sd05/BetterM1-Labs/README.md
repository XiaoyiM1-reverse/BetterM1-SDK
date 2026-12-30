# BetterM1-Labs

[MON-01 值守实验](modules/monitor/README.md)：3.2-f2 实机一次约 120 秒的 CDC 遥测、119 次连续心跳、正常返回及卡端报告通过。[固定模块验证](modules/monitor_modules/README.md)仍为离线测试。

[SDK 驱动配对实验](modules/usb_sdk/README.md)：使用并列 SDK 的 FOTG210 路径，保留历史宿主和报告解码器。

小蚁 M1 的主机测试、ARM 模型与二进制报告工具。用于检查镜像布局、SD 控制器交接、块设备访问和 ELF 装载。模型以合成介质和模拟回调运行，不执行 `MAIN.ELF`，也不验证独立启动。

## 快速检查

USB 实机开发请从 [托管 CDC 操作与诊断](modules/usb_hosted/ACTIVE.md) 开始。3.2-f2 配对实验已在 Windows 上两次通过 17 项逐字节回显（每方向每轮 6978 B，含关闭重开）。使用 [PC 回显检查器](tools/usb_log/hosted_check.py) 保留应用层追踪。早期回显实验的退出证据与 MON-01 遥测分开记录；本仓不分发原始抓包或原厂镜像。

从仓库根目录运行，使用 Python 3.10 或更高版本，保持断言开启：

```sh
python -B tools/test_host.py
python -B tools/test_lab2d_storage.py
```

两组测试均应输出 `OK`。它们只使用标准库、合成报告和临时普通文件，无需 SDK、相机、存储卡或原厂镜像。

## 选择工具

- [工具索引](docs/EXPERIMENTS.md)：按输入和检查目标选择构建器、模型与解码器。
- [离线回归](docs/REGRESSION.md)：配置 ARM 工具链，区分固定 SDK 的 CI 作业和并列仓库联调。
- [只读存储与装载](docs/LAB2D.md)：核对报告和构建清单，解释读取、校验及恢复错误。

本仓库维护模块入口、宿主适配、链接布局、测试夹具和报告格式。公共驱动、FatFs、ELF 加载器由 BetterM1-SDK 维护；联调用 `MAIN.ELF` 由 BetterM1-Firmware 构建。`YILOADER_*` 和 `include/yiloader` 是兼容接口，无需额外检出旧仓库。

[贡献指南](CONTRIBUTING.md) · [测试证据与发布要求](docs/EVIDENCE.md)
