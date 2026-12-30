# BetterM1 · SD05 交接记录（2026-12-31）

这里是开发快照，不是正式固件发布。SDK 仍在仓库根目录；此处四个子目录是可直接浏览的源码副本，不依赖子模块或其他远端仓库是否已同步。

| 工程 | 本地来源版本 | 入口 |
|---|---|---|
| SDK | 89115df | [板级文档](../../docs/SDK_ROADMAP.md)、[存储交接审核](../../tests/storage/ownership04/README.md) |
| YILoader | 9c53ae4 | [加载器](YILoader/README.md)、[只读快照](YILoader/platform/hosted_f2/snapshot/README.md) |
| BetterM1-Labs | 47bce2b | [实验](BetterM1-Labs/README.md)、[内存共存模型](BetterM1-Labs/modules/coexist04/README.md) |
| YILink | 2653113 | [桌面工具](YILink/README.md)、[架构](YILink/docs/ARCHITECTURE.md) |
| BetterM1-Firmware | 58868e9 | [独立 MAIN](BetterM1-Firmware/README.md) |

## 复工

在新工作区克隆 SDK，保留目录名 BetterM1-SDK。将本目录的四个工程复制到 SDK 的**同级**目录再构建，不要覆盖已有工作区。各工程内路径以同级布局为准。SDK 主机回归见[贡献指南](../../CONTRIBUTING.md)。YILink 使用 Python 3.12，在该工程运行 `python -m pip install .`，然后 `python -m yilink`。归档包含两份自研测试样本；历史 out、虚拟环境、实机日志、原厂固件及私有分析环境未收录，依赖这些文件的实验需另行准备。快照中的工作流仅供参考。

## 已有证据和边界

- 3.2-f2：单文件通信、8 KiB 单槽、300 秒驻留、F5/F10 协作式检查点在实机通过；不代表 64 KiB 长期独占或任意指令单步。
- SD05 成功轮：2616 对协议请求应答，驻留 300022 ms / 300 轮，启动时从 FAT32 读取的 1216 B 测试文件快照回传一致。42 和 3 来自内置函数，**不代表外部 ELF 已装载执行**。最终结果为 0，未单独确认本轮拔线恢复。
- 已知间歇性故障：两轮分别在设备时间 49.488 s 和 102.248 s 后查询停答，清 DTR 约 30 s，成功轮约 2 ms。不能以之后通过推断已修复。
- 待办：首先解决原厂卷所有权、DMA 收尾和恢复验证；在线目录、指定文件读写及重新挂载尚未完成。其次核对常驻区与独立样本执行区；当前共存仅有模型结果。不要以缓存快照或内置自测代替验收。
- 最新 GUI 的 SD05 入口是快照与内置自测；此前本地回归 92 项通过。尚未验证全新环境完整复建。
