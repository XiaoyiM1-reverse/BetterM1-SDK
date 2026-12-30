#include <bsp/m1_timer.h>

/* Offline loader fixture. Read through volatile lvalues even at -Os. */
#define DATA_MAGIC 0x314d4244u
const char firmware_version[] = "BetterM1 offline v1";
volatile uint32_t data_cookie = DATA_MAGIC;
volatile uint32_t boot_marker;
volatile uint32_t boot_errors;
volatile uint32_t bss_probe[4];

int main(void)
{
    const volatile char *version = firmware_version;
    uint32_t errors = 0;
    if (data_cookie != DATA_MAGIC)
        errors |= 1u;
    if (boot_marker || boot_errors || bss_probe[0] || bss_probe[3])
        errors |= 2u;
    if (version[0] != 'B' || version[sizeof firmware_version - 2] != '1')
        errors |= 4u;
    if (m1_timer_elapsed(UINT32_MAX, 0u) != 1u)
        errors |= 8u;

    boot_errors = errors;
    boot_marker = errors ? 0u : 1u;
    return (int)errors;
}
