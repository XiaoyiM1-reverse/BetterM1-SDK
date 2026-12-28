#include "bsp/m1_dma.h"
#include "bsp/m1_mmio.h"

#define CHECK(expr) do { if (!(expr)) return __LINE__; } while (0)

int main(void)
{
    volatile uint32_t bank[] = { 1u, 2u, 3u, 0x00100401u, 5u };
    m1_mmio_write32(bank, 4u, 0xabcdefffu);
    CHECK(bank[0] == 1u && bank[1] == 0xabcdefffu && bank[2] == 3u);
    CHECK(m1_mmio_read32(bank, 4u) == bank[1]);
    CHECK(m1_dma1_read_status(bank) == 0x00100401u);
    CHECK(m1_dma1_available(m1_dma1_read_status(bank)));
    CHECK(bank[3] == 0x00100401u && bank[4] == 5u);
    CHECK(!m1_dma1_available(0x00100400u));
    CHECK(!m1_dma1_available(UINT32_MAX));
    CHECK(!m1_dma1_available(0u));
    return 0;
}
