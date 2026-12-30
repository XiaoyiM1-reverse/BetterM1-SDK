# 工具索引

优先运行[离线回归](REGRESSION.md)。下表按检查目标组织，构建脚本与解码器的文件名用于兼容已有工具链，不表示运行顺序。

| 检查目标 | 入口 | 输入与限制 |
| --- | --- | --- |
| 报告与保护区 | [主机用例](../tools/test_host.py)、[介质绑定用例](../tools/test_lab2d_storage.py) | 合成报告和临时文件，无需设备 |
| 模块布局 | [CMake](../CMakeLists.txt)、[模块构建器](../build_lab.py) | 交叉工具链及 SDK；布局检查不执行模块 |
| 宿主交接 | [构建器](../build_lab2c_rtos.py)、[控制流模型](../tools/check_lab2c_flow.py)、[报告解码](../tools/decode_lab2c_rtos.py) | [计时器](LAB2C-TIMER.md)、[窗口及门控](LAB2C-MATRIX.md)、[单扇区读取](LAB2C-READ3.md)、[带前置报告的读取格式](LAB2C-READ2.md) |
| 预留区写入 | [报告判读](LAB2C-RTOS.md)、[写后恢复](LAB2C-RW4.md)、[中断状态](LAB2C-RW5.md) | 专用介质固定布局；读回一致和宿主恢复须分别检查 |
| 原始扇区报告 | [打包器](../build_lab2c_card.py)、[布局工具](../tools/midpoint_card.py) | 区分[分区外预留区](LAB2C-FIRST-WRITE.txt)、[固定分区内覆盖](LAB2C-G-RAW.txt)及[诊断模式](LAB2C-G-DIAG.txt) |
| 块设备复读 | [构建器](../build_lab2d_storage.py)、[模型](../tools/check_lab2d_storage.py) | 检查读取一致性、同步及恢复 |
| FAT32 与 ELF | [构建及模型](../build_lab2d_fat.py)、[报告解码](../tools/decode_lab2d_fat.py) | 使用匹配的 `MAIN.ELF`；[在私有缓冲区核对段内容](LAB2D.md)，不跳转 |

设备包的说明按相应构建模式单独分发。涉及物理介质的工具不属于默认离线回归；使用前应核对版本、绑定布局与恢复条件。参见[测试证据与发布要求](EVIDENCE.md)。
