# M1 寄存器访问层（MMIO）

## 1　接口特性

头文件：[bsp/m1_mmio.h](../bsp/include/bsp/m1_mmio.h)。原生字节序，32 位单次访问，偏移量单位为**字节**。这是访问原语，不是具有独立基址或复位状态的外设。

| 函数 | 方向 | 返回 | 操作 |
|---|---|---|---|
| `m1_mmio_read32(base, offset)` | R | `uint32_t` | 读取 `base + offset` |
| `m1_mmio_write32(base, offset, value)` | W | `void` | 写入整个字，不预读、不回读 |

`base` 为 CPU 可访问的映射首址，不是 DMA 地址。调用前保证基址和偏移均为 4 的倍数、加法不溢出、地址在映射内、供电及时钟有效。函数不检查地址，也不捕获总线异常。只用于允许字访问的寄存器。

## 2　访问属性与顺序

| 属性 | 操作规则 |
|---|---|
| RO / WO | 分别只读 / 只写，禁止以回读确认 WO 写入 |
| W1C | 仅写需确认的置位掩码，禁止通用读改写 |
| R/W 异义 | 读状态、写命令分别处理；读值不是可恢复镜像 |
| 未知 | 不推定复位值，不进行试写 |

`volatile` 用于保留寄存器访问，不建立外设所有权，不替代内存映射属性、[写缓冲排空](M1_CPU.md)、缓存维护或设备完成检查。

## 3　DMA1_STAT 访问实例

| 基址 | 偏移 | 有效地址（恒等映射） | 宽度 | 复位值 |
|---|---|---|---|---|
| `0x300A9000` | `0x0C` | `0x300A900C` | 32 | 未知 |

```c
#include "bsp/m1_dma.h"

int sample_dma1(const volatile void *mapped_base)
{
    uint32_t status = m1_dma1_read_status(mapped_base);
    return m1_dma1_available(status);
}
```

`DMA1_STAT[0]` 为轮询条件，SDK 额外排除全 1 读数。B618 静置样本 `0x00100401` 满足条件，不能据此判定通道归属。详见 [DMA1](M1_DMA.md)。[主机测试](../tests/test_mmio.c) 用内存验证偏移、相邻字及状态判定，不测总线时序。
