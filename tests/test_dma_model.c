#include "dma_model.h"

#define CHECK(x) do { if (!(x)) return __LINE__; } while (0)

int main(void)
{
    struct dma1_model s = {0, true, true, 0x101200, 512, 0x100401};
    struct dma1_effects e = dma1_interrupt(&s);
    CHECK(!e.count && !e.channel_mask && !e.port_mask && s.next_length == 512);
    s.mode = 2;
    e = dma1_interrupt(&s);
    CHECK(e.count == 3 && !e.channel_mask && !e.port_mask && !s.next_length);
    CHECK(e.writes[0].offset == 4 && e.writes[0].value == 0x101200);
    CHECK(e.writes[1].offset == 8 && e.writes[1].value == 512);
    CHECK(e.writes[2].offset == 12 && e.writes[2].value == 0x100401);
    e = dma1_interrupt(&s);
    CHECK(!e.count && e.channel_mask == 2 && e.port_mask == 1);
    s.mode = 1;
    e = dma1_interrupt(&s);
    CHECK(e.channel_mask == 2 && !e.port_mask);
    s.mode = 2;
    s.channel_notify = false;
    e = dma1_interrupt(&s);
    CHECK(!e.channel_mask && e.port_mask == 1);
    s.port_notify = false;
    e = dma1_interrupt(&s);
    CHECK(!e.channel_mask && !e.port_mask);
    return 0;
}
