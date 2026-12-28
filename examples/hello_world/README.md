# ARM926EJ-S RAM 入口示例

用途：在没有原厂库、操作系统和 C 运行库时检查入口、栈、零初始化及 SDK 链接。地址为虚构测试布局，不是相机装载地址。无需安装卡包。

从 SDK 根目录运行（PowerShell，GNU Arm Embedded）：

```powershell
cmake -E make_directory build
arm-none-eabi-gcc -mcpu=arm926ej-s -marm -mfloat-abi=soft -Os -ffreestanding -nostdlib -Wall -Wextra -Werror -Ibsp/include -Icore/include -T linker/ram_example.ld startup/ram_entry.S examples/hello_world/main.c bsp/timer/m1_timer.c -o build/hello.elf
arm-none-eabi-nm -u build/hello.elf
arm-none-eabi-size build/hello.elf
```

预期：无未定义符号。入口 `_start` 位于 `0x10000000`，仅适用于预装载 `.text`、`.data` 的 16 KiB 测试 RAM，ARM 特权态、IRQ/FIQ 已屏蔽。SP 初值 `0x10004000`，向下增长，预留至少 1 KiB；清零 `.bss` 后调用 `main`。没有向量表、时钟、MMU 或外设初始化。若 `main` 返回则原地停留。

调试符号 `entry_cpsr` 保存 C 入口状态；`heartbeat` 从 0 开始，每 32 个合成计数递增，首次跨越 32 位回绕。不是定时信号。链接成功不等同于已在相机运行。
