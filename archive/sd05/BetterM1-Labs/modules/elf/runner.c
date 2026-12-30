#include "module_loader.h"
#include "betterm1/log.h"
extern int32_t invoke(uint32_t, const struct yl_api *, uint8_t *);
static uint32_t mode;
static uint32_t now(void) { return mode == 1 ? 0 : 7; }
static void output(const char *p, uint32_t n) {
    betterm1_log_write(p,n);
    if (mode == 3) *(volatile uint8_t *)(YL_BASE + YL_STACK) = 0;
    if (mode == 5) *(volatile uint8_t *)(YL_BASE + YL_SLOT - 1) = 0;
}
static int copy(void *src, uint32_t off, void *dst, uint32_t n) {
    const uint8_t *p = (const uint8_t *)src + off;
    for (uint32_t i=0;i<n;i++) ((uint8_t *)dst)[i]=p[i];
    return 0;
}
static size_t sink(const char *p, size_t n, void *out) {
    for (size_t i=0;i<n;i++) ((char *)out)[i]=p[i];
    return n;
}
uint32_t run(uint32_t size, uint32_t crc, uint32_t scenario, int32_t *out) {
    static struct yl_runtime rt;
    struct yi_elf_reader r = {copy, (void *)0x200000, size};
    struct yl_api api = {scenario == 2 ? 99 : YL_ABI, sizeof(api), YL_LOG|YL_TIME, output, now};
    mode = scenario;
    rt.busy = scenario == 6;
    enum yl_status status = yl_run(&rt,&r,crc,(uint8_t *)YL_BASE,YL_SLOT,&api,invoke,out);
    if (scenario == 6) rt.busy = 0;
    betterm1_log_try_drain(sink,out+1,5);
    return status;
}
