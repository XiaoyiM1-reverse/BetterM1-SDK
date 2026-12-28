#include "dma_model.h"
#include "bsp/m1_dma.h"

struct dma1_effects dma1_interrupt(struct dma1_model *state)
{
    struct dma1_effects result = {0};
    if (!state->mode)
        return result;
    if (state->next_length) {
        result.writes[0].offset = M1_DMA1_MEM_ADDR;
        result.writes[0].value = state->next_addr;
        result.writes[1].offset = M1_DMA1_LENGTH;
        result.writes[1].value = state->next_length;
        result.writes[2].offset = M1_DMA_STATUS;
        result.writes[2].value = state->next_command;
        result.count = 3;
        state->next_length = 0;
        return result;
    }
    if (state->channel_notify)
        result.channel_mask = 1u << 1;
    if (state->mode == 2 && state->port_notify)
        result.port_mask = 1;
    return result;
}
