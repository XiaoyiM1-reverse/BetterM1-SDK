# SD05 配套源码与兼容性

本目录包含四个独立工程的源码快照，不参与 SDK 默认构建，不依赖 Git 子模块。版本标识对应各工程的来源提交，不是固件发布标签。

| 工程 | 本地来源版本 | 入口 |
|---|---|---|
| SDK | 89115df | [板级文档](../../docs/SDK_ROADMAP.md)、[存储交接审核](../../tests/storage/ownership04/README.md) |
| YILoader | 9c53ae4 | [加载器](YILoader/README.md)、[只读快照](YILoader/platform/hosted_f2/snapshot/README.md) |
| BetterM1-Labs | 47bce2b | [实验](BetterM1-Labs/README.md)、[内存共存模型](BetterM1-Labs/modules/coexist04/README.md) |
| YILink | 2653113 | [桌面工具](YILink/README.md)、[架构](YILink/docs/ARCHITECTURE.md) |
| BetterM1-Firmware | 58868e9 | [独立 MAIN](BetterM1-Firmware/README.md) |

## 构建环境

在新工作区克隆 SDK，保留目录名 BetterM1-SDK。将本目录的四个工程复制到 SDK 的**同级**目录再构建，不要覆盖已有工作区。各工程内路径以同级布局为准。SDK 主机回归见[贡献指南](../../CONTRIBUTING.md)。YILink 使用 Python 3.12，在该工程运行 `python -m pip install .`，然后 `python -m yilink`。归档包含两份自研测试样本；历史 out、虚拟环境、实机日志、原厂固件及私有分析环境未收录，依赖这些文件的实验需另行准备。快照中的工作流仅供参考。

## 功能与限制

| 项目 | 适用条件与限制 |
|---|---|
| 平台 | 3.2-f2 托管环境。RAM 单槽 8 KiB；300 s 驻留测试不覆盖完整 64 KiB 区域。 |
| 调试 | F5 继续，F10 运行至下一协作式检查点，不是 CPU 指令单步。 |
| 存储 | FAT32 启动期只读快照。USB 查询返回 RAM 副本，不提供在线目录、文件更新或重新挂载。卷所有权、DMA 收尾与恢复须独立确认。 |
| 自测 | 42 和 3 是内置函数返回值，不表示外部 ELF 已执行。常驻程序与独立样本共存仅在模型中验证。 |
| 已知限制 | USB 查询可能间歇性停答。应用完成、DTR 清除和原厂功能恢复为三个独立判据。 |

## 测量数据（非额定指标）

| 测试条件 | 观察值 | 适用范围 |
|---|---|---|
| SD05 联合自测 | 2,616 对请求应答；300,022 ms / 300 轮；1,216 B 快照一致；返回 0 | 未确认拔线恢复 |
| USB 查询停答 | 设备时间 49.488 s、102.248 s；清 DTR 约 30 s，正常对照约 2 ms | 样本值，不是固定超时阈值 |
| 托管回显 | 2 组各 17 项，1–1,025 B 边界样本，每组每方向 6,978 B；含串口重开 | 主机与总线数据一致；缺少卡端退出报告，端口移除样本约 78.7 s |
| 托管空闲 | DAR 低字节 `0x04 → 0x84`，约 120 s 后返回 | 不表示活动传输后的恢复时间 |
| YILink | 本地回归 92 项通过 | 不含全新环境复建验证 |
