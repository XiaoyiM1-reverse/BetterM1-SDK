/* Fixed 3.2-f2 OEM task ABI from hosted_f2/lab2d_storage.c. No card IO. */
#include <stdint.h>
#include "yl_online.h"

_Static_assert(YL_SINGLE_SLOT == 1 && YL_RAM_MAX == 8192, "single03 RAM contract");
#define HOST __attribute__((section(".host")))
#define CREATE ((int (*)(uint32_t *))0x2eacu)
#define START ((int (*)(uint32_t,uint32_t))0x312cu)
#define DROP ((int (*)(uint32_t))0x3048u)
#define EXIT ((int (*)(void))0x32a0u)
extern const char __image_end[];
extern int run_fixed(void);
static struct {
    volatile uint32_t started;
    volatile int result;
    uint32_t stack[2048] __attribute__((aligned(32)));
} single_host __attribute__((section(".host_rw"),aligned(32))) = {0};

static HOST void task(void)
{
    single_host.result = run_fixed();
    (void)EXIT();
}

HOST uint32_t yl_entry(uint32_t cpsr)
{
    volatile const uint32_t *image = (volatile const uint32_t *)0x415da000u;
    const uint32_t bytes = (uintptr_t)__image_end - 0x015da000u;
    if ((cpsr & 255u) != 0x13u || single_host.started || image[2] != bytes) return 0;
    uint32_t sum = 0;
    for (unsigned i = 0; i < bytes / 4; ++i) sum += image[i];
    if (sum) return 0;
    single_host.started = 1;
    uint32_t args[8] = {0, 0x21, (uintptr_t)task, 0x13, sizeof single_host.stack,
                        0, 0, (uintptr_t)single_host.stack};
    int id = CREATE(args);
    if (id <= 0 || id > 500) return 0;
    if (START(id, 0)) {
        (void)DROP(id);
        return 0;
    }
    return 1;
}
