# single03：3.2-f2 固定 DBG2 单文件原型（离线）

从此目录执行 `python -B build.py`，然后 `python -B check.py`。需同级 BetterM1-SDK 和 YILoader（含 YL_SINGLE_SLOT 支持）、GNU Arm Embedded 含 nano.specs、Python 及 Unicorn。构建只写 Labs 的 `out/single03/`。仅 `M1PLUS.BIN` 是镜像；`single03.elf`、map 和 raw 二进制是离线分析中间件。无安装、无读写卡操作、无旧包替换。

复用 YILoader `boot02_entry.S` 和 hosted_f2 的任务创建/启动/失败删除约定。区别：原打包器要求空客体区；这里把 debug02 静态链接进相同窗口，用固定 `bl main` 切栈调用，无 FAT、SD、TEST.ELF、下载执行或可选入口。保持原 PLUS 头和加和校验（仅检错，不鉴权）。YL02 上传仅为 RAM 数据；`YL_SINGLE_SLOT=1`，8192 B，成功 BEGIN 后旧数据立即失效，撤销也不恢复。沿用 DBG2 build 0x02000001，不能仅凭协议版本区分旧双槽包。

本次 `-Os -Wall -Wextra -Werror` ARM926 构建：

| 区域 | 起点 | 字节 |
| --- | --- | ---: |
| 宿主 RX | 0x015da020 | 384 |
| 宿主 RW（含 8192 B 任务栈） | 0x415da1a0 | 8224 |
| 固定程序 RX | 0x015e4000 | 32752 |
| 固定程序 data + bss | 0x415ee000 | 448 + 14784 |
| 程序栈 | 0x415f2000 | 8192 |

RW 末端距 32 B 栈保护区余 1120 B。镜像含头、空隙、零填充及尾保护区共 106528 B，SHA256 `3c4f56673f4b0ac2770fa9ce39700c24d0552ff808e941cf9409371cb2e9acfd`。保护区为布局预留，不是硬件保护。

`check.py` 从实际 PLUS 字节启动，模型替代 OEM 缓存/任务调用和 main，检查成功、重入、掩码不符、损坏、非法任务号、启动失败删除及栈恢复。另行直接运行真实前台服务，替代 CDC，148 次请求覆盖 8192 B 往返、撤销后失效、断点 1/3/6、退出 ACK。两段模型不是实机端到端测试，别名为独立副本。

仅适配已知 3.2-f2 地址和 OEM API；宿主栈须在加载窗口之外、PLUS 完整复制并同步缓存、SVC 且 IRQ/FIQ 可用。窗口被占用、固件或任务 ABI 不符、USB 未释放、启动前已插线、时钟/心跳异常时不适用。沿用 debug02 的等待、失联超时和恢复失败驻留分支；启动成功仅表示任务已调度。未验证实机缓存、栈高水位、看门狗、功耗、长时驻留、USB 枚举及退出恢复，不是实机通过包。
