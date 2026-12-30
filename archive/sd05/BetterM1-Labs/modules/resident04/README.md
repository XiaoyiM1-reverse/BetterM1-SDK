# resident04：自有 RAM 槽驻留诊断（仅离线）

在本目录运行 `python -B build.py` 后运行 `python -B check.py`。依赖同级工作区 BetterM1-SDK、YILoader（stream.c 的 YL_DEBUG02 + YL_RAM4 分派）、GNU Arm Embedded 含 nano.specs、Python 和 Unicorn。输出在本目录 out/。只构建和模拟，不安装、不操作卡或设备。

沿用 single03 的 3.2-f2 host、fixed、链接布局和 debug02 的前台 USB 会话。没有新增或接管原厂任务、ISR 或定时器；由同一前台轮询串行处理请求和页面。resident.c 内含一次 yl_online.c 以使用真实的 slots[0]、pending.size、published；不要再单独编译 yl_online.c。无额外槽、地址参数、外部程序或 SD。只适用 single03 已知布局和 OEM ABI；保留其时钟停滞、让出失败、CDC 失联退出等保护。未实测看门狗、缓存别名、栈高水位、USB、时延、功耗或恢复。模拟的毫秒来自测试输入，不代表实机驻留验证。

## RAM4 协议

YL 帧、序号、响应位和状态字节沿用 YL02。DBG2 0x30..33 保留，build 改为 `0x04000001`。先发空 0x35 取 build/session；仅在 DBG2 等待或暂停且 RAM 未发布、没有任何上传事务时启动。不要为启动诊断自动发送 HELLO/ABORT（会取消原有事务）。

| 命令 | 请求体 | 行为 |
| --- | --- | --- |
| 0x34 START | LE u32 build, session | 每会话一次，先独占再填充 8192 B，状态为 RUNNING |
| 0x35 STATUS | 空 | 取当前或锁存结果，不修改上传状态 |
| 0x36 STOP | LE u32 build, session | 仅运行中有效，释放槽，保留 STOPPED 报告 |

成功响应在 YL_OK 后跟 48 B，LE 12 个 u32：ASCII `RAM4`、build、session、state（0 IDLE / 1 RUNNING / 2 PASS / 3 FAIL / 4 STOPPED）、elapsed_ms、完整轮数、下一页（故障时为故障页）、首错字节偏移（无错 0xffffffff）、期望字节、实际字节、8192、256。错误仅返回状态字节：长度错误 1，令牌或状态冲突 2。运行中拒绝 BEGIN 和 DBG2 控制，HELLO 不释放诊断锁。终态允许上传，诊断内容始终不发布；退出用 DBG2 END。令牌用于区分会话，不鉴权。

模式为 `((i*73) ^ ((i>>8)*151) ^ 0xa5) & 255`，i 为槽内字节偏移。START 所在 poll 采样计时，单次填充后只读；每秒开始一轮、每 poll 一页 256 B，共 32 页，按 u32 毫秒差处理回绕。300000 ms 时或以后必须重新开始并完成最后一轮才 PASS。迟到不补轮，PASS 表示实际完成的轮次无错，不保证精确 300 轮；验收时另核对轮数和耗时。首错立即锁存，不修复。保持 CDC 连接并停在 DBG2 等待/暂停状态；连续失联 30 s 会结束会话，结果不跨重启保存。

## 本次离线结果

`-Os -Wall -Wextra -Werror` ARM926：host RX/RW 384/8224 B，程序 RX 33440 B，data+bss 448+14816 B，距栈保护区余 1088 B，程序栈 8192 B。PLUS 长度 106528 B。测试复用 single03 的 OEM/CDC 仿真桩，执行 resident04 镜像字节，验证 5 组启动、148 个原协议请求、一次填充恰好写 8192 字节、回绕下 300 秒 300 轮、迟到末轮、上传中和已发布互斥、停止，以及偏移 0/255/256/8191 的模拟故障。故障注入只在 Python 模型中执行，设备协议无此接口。
