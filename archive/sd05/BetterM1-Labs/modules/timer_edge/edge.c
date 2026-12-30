#include "module_abi.h"
#define BUF 0x415e5000u
#ifdef HOST_REPORT
extern int __real_d_fat_run(uint32_t *);
int __wrap_d_fat_run(uint32_t *r) {
    int rc = __real_d_fat_run(r);
    if (r[33]) for (unsigned i=0; i<63; ++i)
        r[64+i] = ((volatile const uint32_t *)BUF)[i];
    return rc;
}
#else
#include "core/m1_cpu.h"
#include "bsp/m1_timer_channel.h"
enum { PRE=32, POST=16, STILL=1024, LIMIT=1u<<23, EDGE=M1_TIMER5_MODULUS };
enum { CONTROL=1, STATE=2, STALL=4, EXHAUSTED=8, UNEXPECTED=16, OVER=32 };
struct capture {
    uint32_t magic, tag, sp, in, out, ctrl, end, total, post, flags;
    uint32_t hits, repeats, first_over, peak, held;
    uint32_t before[PRE], after[POST];
};
_Static_assert(sizeof(struct capture)==63*4, "report layout");
static volatile struct capture r = {.magic=0x35474445u, .tag=LC_RUN_TAG};
static volatile unsigned entered;
__asm__(".text\n.global probe\nprobe:\n mov r1, sp\n ldr r2, =0x415f4000\n"
        " cmp r1, r2\n mvnne r0, #0\n bxne lr\n b edge\n .ltorg\n");
int32_t edge(const struct yl_api *api, uintptr_t sp) {
    if (api->version!=YL_ABI || api->size!=sizeof *api || entered++ ||
        (uintptr_t)&r!=BUF || (m1_cpu_read_cpsr()&255)!=0x13) return -1;
    const struct m1_timer_channel *t=m1_timer_channel_get(5);
    const volatile uint32_t *ctrl=(const volatile uint32_t *)t->control_address;
    const volatile uint32_t *count=(const volatile uint32_t *)t->count_address;
    unsigned n=0, post=0, same=0, flags=0;
    uint32_t prev=0, peak=0;
    r.sp=sp;
    r.in=m1_cpu_read_cpsr()&255;
    r.ctrl=*ctrl;
    if (r.ctrl!=0xb71b0010u && r.ctrl!=0xb71b0050u) flags=CONTROL;
    else while (n<LIMIT) {
        uint32_t x=*count;
        if (post || x<prev) {
            if (x<prev && (post || prev<EDGE-4096 || x>4096)) flags|=UNEXPECTED;
            r.after[post++]=x;
        } else r.before[n&(PRE-1)]=x;
        if (n && x==prev) {
            ++same;
            ++r.repeats;
            if (x==EDGE) ++r.held;
        } else same=0;
        if (x==EDGE) ++r.hits;
        if (x>EDGE && !(flags&OVER)) {
            flags|=OVER;
            r.first_over=x;
        }
        if (x>peak) peak=x;
        prev=x;
        ++n;
        if (same==STILL) { flags|=STALL; break; }
        if (post==POST) break;
    }
    r.end=*ctrl;
    r.out=m1_cpu_read_cpsr()&255;
    if (n==LIMIT && post!=POST && !(flags&STALL)) flags|=EXHAUSTED;
    if (r.ctrl!=r.end) flags|=CONTROL;
    if (r.in!=0x13 || r.out!=0x13) flags|=STATE;
    r.total=n;
    r.post=post;
    r.peak=peak;
    r.flags=flags;
    return flags ? -4 : 0x454c4601;
}
#endif
