#include "echo.h"
#include "m1_cdc.h"

/* Loader service ABI is supplied by the hosted model, never a USB MMIO backend. */
__attribute__((used, section(".rodata.module")))
static const char module_name[] = "cdc_echo_elf: ARM926 model only";

static uint32_t cdc_read(void *ctx, void *data, uint32_t capacity)
{
    (void)ctx;
    return m1_cdc_read(data, capacity);
}

static uint32_t cdc_write(void *ctx, const void *data, uint32_t length)
{
    (void)ctx;
    return m1_cdc_write(data, length);
}

int module_main(void)
{
    cdc_echo_t echo;
    cdc_echo_init(&echo);
    for (;;) {
        if (!m1_cdc_poll()) return -1;
        (void)cdc_echo_step(&echo, cdc_read, cdc_write, 0);
    }
}
