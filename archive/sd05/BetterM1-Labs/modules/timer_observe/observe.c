#include "module_abi.h"
#define BUF 0x415e5000u
#ifdef HOST_REPORT
extern int __real_d_fat_run(uint32_t *);
int __wrap_d_fat_run(uint32_t *r) {
    int rc = __real_d_fat_run(r);
    if (r[33]) for (unsigned i=0; i<38; ++i)
        r[64+i] = ((volatile const uint32_t *)BUF)[i];
    return rc;
}
#else
#include "core/m1_cpu.h"
#include "bsp/m1_timer_channel.h"
static volatile uint32_t result[38] = {0x354d4954u, LC_RUN_TAG};
static volatile unsigned entered;
static int sample(void *ctx, uintptr_t a, uint32_t *v) {
    (void)ctx;
    if (a != 0x22810050u && a != 0x22810054u) return -1;
    *v = *(volatile const uint32_t *)a;
    return 0;
}
__asm__(".text\n.global probe\nprobe:\n mov r1, sp\n ldr r2, =0x415f4000\n"
        " cmp r1, r2\n mvnne r0, #0\n bxne lr\n b observe\n .ltorg\n");
int32_t observe(const struct yl_api *api, uintptr_t sp) {
    if (api->version!=YL_ABI || api->size!=sizeof *api || entered++ ||
        (uintptr_t)result!=BUF || (m1_cpu_read_cpsr()&255)!=0x13) return -1;
    result[2]=sp;
    uint32_t prev=0, total=0;
    for (unsigned i=0;i<16;i++) {
        struct m1_timer_sample s;
        uint32_t delta=0;
        if (m1_timer_channel_read(5,sample,0,&s)) return -2;
        if (!i) result[3]=s.control;
        if (s.control!=result[3]) return -3;
        if (i && (m1_timer_delta(M1_TIMER5_MODULUS,prev,s.count,&delta) || delta>6000000u)) return -4;
        result[6+i*2]=s.count;
        result[7+i*2]=delta;
        total+=delta;
        prev=s.count;
    }
    result[4]=total;
    result[5]=m1_cpu_read_cpsr()&255;
    return total && result[5]==0x13 ? 0x454c4601 : -5;
}
#endif
