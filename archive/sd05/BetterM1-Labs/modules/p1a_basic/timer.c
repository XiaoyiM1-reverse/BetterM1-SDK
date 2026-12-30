#include "bsp/m1_timer.h"

/* Offline samples spanning a single 32-bit wrap. The second is in BSS. */
static volatile uint32_t start = UINT32_MAX - 2u;
static volatile uint32_t now;

int main(void)
{
    return (int)m1_timer_elapsed(start, now);
}
