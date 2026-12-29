# M1 USB 板级接口：准入检查

**状态：物理后端未实现，默认关闭。** `BetterM1::USBBoard` 只生成诊断报告，不探测寄存器，不取得所有权，不返回 I/O 回调。板级资料缺失时传入 `NULL` 或零初始化快照。此组件未内置任何已验证的板级参数。

## 1. 接口

```c
#include "bsp/m1_usb_board.h"
m1_usb_board_report_t m1_usb_board_prepare(const m1_usb_board_evidence_t *evidence);
```

输入在调用期间保持稳定。`verified` 是调用方按板卡版本、芯片修订和运行环境核对的证据集合，不是硬件寄存器或运行授权。`owner` 是独立的当前所有权快照：`M1_USB_OWNER_UNKNOWN`（默认）、`M1_USB_OWNER_HOST`、`M1_USB_OWNER_EXCLUSIVE`。独占要求原持有方已阻止重入、排空队列、停止 DMA、解绑 IRQ 并移交控制器、PHY 和专用 RAM；链加载本身不代表移交。

## 2. 证据字段

下表为 `M1_USB_BOARD_` 前缀的**软件位**。每项须有独立的板级依据；参考 IP 头文件或主机模型通过测试均不计入。

| 位 | 字段 | 核对内容 |
|---:|---|---|
| 0 | `WINDOW` | IP 修订、地址窗口、映射属性、访问宽度、复位值和读副作用 |
| 1 | `STATUS_ACK` | 各状态源清除语义、错误位和应答顺序 |
| 2 | `IRQ_ROUTE` | 中断源、路由、屏蔽及控制器应答 |
| 3 | `CLOCK_RESET` | 电源域、门控、时钟源、复位顺序与稳定时间 |
| 4 | `PHY_VBUS` | 引脚、PHY、VBUS 检测、上拉与软断开时序 |
| 5 | `EP_FIFO` | 速度、方向、端点与 FIFO 容量及映射、SETUP 和地址生效时序 |
| 6 | `DMA_MAP` | CPU 到设备总线地址、可达范围、对齐、长度与边界 |
| 7 | `CACHE` | 缓存行独占、clean、写缓冲排空、invalidate 顺序 |
| 8 | `DMA_STOP` | 启动、完成、残量、失败、取消和可回收缓冲的停止确认 |
| 9 | `TIMEBASE` | 独立计时源、回绕、超时和恢复条件 |

## 3. 返回值

`missing` 为未核对项掩码。`blockers` 按位组合，前缀同上：

| 字段 | 置位条件 |
|---|---|
| `INVALID` | 空指针、未知证据位或非法所有权值；整份快照作废，按全部缺失且未独占处理 |
| `NOT_OWNED` | 未确认独占 |
| `INCOMPLETE` | `missing` 非零 |
| `NO_BACKEND` | 恒置位；即使 `missing == 0` 且独占，也没有物理访问路径 |

检查无全局状态、无堆分配、无等待或外设操作。ARM926EJ-S、GCC 15.2.1、Release `-Os` 下检查对象 `.text` 96 B、`.data` 和 `.bss` 均 0 B；不含 USB 核心、栈和调用方。未测硬件时序与功耗。

## 4. 注入合同和测试

主机测试单独用 `m1_usb_model_io()` 生成 `m1_usb_io_t`。其字节偏移、32 位访问、W1C、事件、通道路由和完成标签只属于模拟合同。`simulation` 与 `exclusive` 是模型入口条件，不映射到上述证据。物理后端应单独定义访问与应答操作，不得把模拟偏移加到硬件基址。参见 [USB DCD 平台约束](../../../docs/USB_DCD.md)。

从本目录独立构建：

```sh
cmake -S . -B build-host -DBUILD_TESTING=ON
cmake --build build-host --config Release
ctest --test-dir build-host -C Release --output-on-failure
```

`usb_board` 遍历全部 1024 组证据与三种所有权，另测非法快照、清除方式未知或 W0C、非独占时初始化零写入，以及 W1C 模型连接、复位、断开。`usb_model` 检查控制器模型。交叉构建不编译主机模型及测试：

```sh
cmake -S . -B build-cross -G Ninja -DCMAKE_SYSTEM_NAME=Generic -DCMAKE_C_COMPILER=arm-none-eabi-gcc -DCMAKE_TRY_COMPILE_TARGET_TYPE=STATIC_LIBRARY -DCMAKE_BUILD_TYPE=Release "-DCMAKE_C_FLAGS=-Wall -Wextra -Werror -fanalyzer"
cmake --build build-cross --target betterm1_usb_board
arm-none-eabi-nm build-cross/libbetterm1_usb_board.a
arm-none-eabi-size build-cross/libbetterm1_usb_board.a
```
