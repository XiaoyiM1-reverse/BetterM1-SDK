# P1-A：可返回 ARM926 ELF（仅离线）

在本目录用 Python 3 和 ARM GNU Toolchain 运行 `python build.py`。可用
`--app hello` 或 `--app timer` 独立构建；`--sdk` 或 `YILOADER_SDK`
指定 SDK 根目录，`--out` 指定输出目录。默认使用与 Labs 并列的 BetterM1-SDK。

| 默认产物 | 验证点 | 首次调用返回值 |
| --- | --- | --- |
| `build/hello.elf` | `.data` 初值、`.bss` 调用计数 | 42 |
| `build/timer.elf` | SDK `m1_timer_elapsed(0xfffffffd, 0)`，模拟一次回绕 | 3 |

两个文件分别加载。每次加载必须复制各段文件内容、清零其内存尾部，再提供
8 字节对齐的 SP `0x415f4000` 和有效 LR，按 ARM AAPCS 调用 `_start`。
入口调用 `int main(void)`，经 `bx lr` 将 r0 交还调用者；不读服务表。
不复用会重新设置 SP、清零 BSS 和停机的 `ram_entry.S`。

两段 PT_LOAD 按 RX、RW 排列，VMA = LMA。RX 从 `0x015e4000` 开始，
RW 使用 `+0x40000000` 别名，从 `0x415ee000` 开始，止于 `0x415f1fe0`
之前；之后保留 32 B 低守卫和 8 KiB 栈。两个样本的 RW 均为 4 B 数据和
4 B BSS；入口自身使用 8 B 栈。无外设访问，Timer 不代表实测频率或延迟。

CHAINLOAD 仅作离线契约区分：非返回式移交不使用这里的 LR 返回约定。
本目录不生成或执行 CHAINLOAD，也不部署镜像。
