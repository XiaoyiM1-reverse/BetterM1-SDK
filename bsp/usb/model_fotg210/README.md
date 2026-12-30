# FOTG210 寄存器模型

`BetterM1::FOTG210Model` 提供 [HAL](include/bsp/m1_fotg210_model.h)。初始化后调用 `bm_fotg210_model_hal`，使用 `advance` 推进毫秒；单槽地址 0x10000，`delay_ms` 指定 START 时的延迟。`start_stuck` 阻止自动完成，`irq` 可单独置位，`w1c=false` 为写零清除对照。仅模拟寄存器、时间和所有权，不扮演 USB 主机，也不搬运实际负载；总线枚举与回显由外部 ARM 模型验证。
