# M1 内存视图与区间检查

外部工程在引入 SDK 前启用 `BETTERM1_MEMORY`，链接 `BetterM1::Memory`，包含 `<bsp/m1_memory.h>`。本库只计算地址，不解引用目标内存、不操作缓存或分配资源。无动态分配、可写全局状态和硬件依赖。

## 地址契约

输入为 32 位 CPU 字节地址和非零字节数。整个半开区间必须落在同一个窗口。物理偏移 P 为地址减去窗口起点：

| CPU 窗口 | 视图 |
| --- | --- |
| `[0x00000000, 0x10000000)` | 低地址，只读与取指视图 |
| `[0x40000000, 0x60000000)` | 非缓存数据 |
| `[0xC0000000, 0xE0000000)` | 高地址缓存视图 |

`m1_mem_normalize` 输出 P。P 大于等于 `0x10000000` 时没有低别名，不能把 P 当成 CPU 地址传回。`m1_mem_cached` 和 `m1_mem_uncached` 从原 CPU 地址转换到对应高地址。转换失败返回 `false`，保留输出值。视图转换不保证实际内存可用，跨视图访问仍需单写者和对应的缓存维护。

`m1_mem_region` 按 P 区分堆头、SAFE、PLUS、堆尾及内核堆。跨边界返回 `M1_MEM_MIXED`，窗口外或空区间返回 `M1_MEM_INVALID`，其余未分类区域返回 `M1_MEM_OTHER`。`m1_mem_overlaps` 按 P 判断冲突，首尾相接不冲突，非法输入按冲突处理。

## 布局与所有权

`m1_mem_in_plus` 仅判断区间是否在 `[0x015DA000, 0x016D7000)`。该长度是含文件头的装载上限，不是空闲容量。`m1_mem_owned` 另需调用方从受信任的布局或分配器取得当前独占区间；授权本身必须完整位于 PLUS，且覆盖目标。不得从待装载镜像的请求反推授权。该检查不处理并发仲裁、分配有效期或执行权限。

```c
bool prepare_buffer(uint32_t addr, uint32_t bytes, uint32_t slot,
                    uint32_t capacity, uint32_t *uncached)
{
    return m1_mem_owned(addr, bytes, slot, capacity) &&
           m1_mem_uncached(addr, bytes, uncached);
}
```

## 离线验证

从本目录运行。ARM 模型需要 GNU Arm Embedded 工具链和 Python Unicorn 2.1，使用与主机相同的检查集，在独立只读代码区和 4 KiB 栈上执行；不模拟板级缓存或 DMA。

```sh
cmake -S . -B build-host
cmake --build build-host --config Release
ctest --test-dir build-host -C Release --output-on-failure
python tests/arm_model.py build-arm
```
