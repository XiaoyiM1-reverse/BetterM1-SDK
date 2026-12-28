#ifndef M1_DMA_MODEL_H
#define M1_DMA_MODEL_H

#include <stdbool.h>
#include <stdint.h>

/* Software IRQ input and one invocation's effects, not live MMIO. */
struct dma1_model {
    unsigned mode;
    bool channel_notify, port_notify;
    uint32_t next_addr, next_length, next_command;
};

struct dma1_effects {
    struct { uint32_t offset, value; } writes[3];
    unsigned count;
    uint32_t channel_mask, port_mask;
};

struct dma1_effects dma1_interrupt(struct dma1_model *state);
#endif
