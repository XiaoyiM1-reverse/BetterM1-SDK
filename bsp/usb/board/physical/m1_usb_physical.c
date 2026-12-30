/* Physical ARM926EJ-S backend. The caller retains exclusive ownership
 * through prepare, polling, DCD quiesce/deinit and release, in that order. */
#include "bsp/m1_usb_physical.h"
#include "core/m1_cpu.h"
static m1_usb_physical_status_t state;
static m1_usb_access_t access;
static bool active_owner_ok(void) { return access.owner && access.owner(); }
static void branch_event(unsigned id) { if (access.event) access.event(id); }
const m1_usb_physical_status_t *m1_usb_physical_status(void) { return &state; }

#define REG(a) (*(volatile uint32_t *)(uintptr_t)(a))
#define USB(off) REG(0x21000000u + (off))
#define CLOCK REG(0x300b0000u)
#define TIMER_CTRL REG(0x22810050u)
#define TIMER_COUNT REG(0x22810054u)

enum {
    CLOCK_MASK = 0x7e, CLOCK_GATE = 0x40,
    MAIN = 0x100, PHY = 0x114, VDMA_EP0 = 0x300,
    VDMA_STATUS = 0x328, VDMA_ENABLE = 0x330,
    GLOBAL_IRQ_EN = 4, SW_RESET = 16, CHIP_EN = 32,
    TIMER_PERIOD = 12000000, TICKS_PER_MS = 12000,
    PROBE_TICKS = 1200, SETTLE_TICKS = 24000,
    STUCK_POLLS = 100000, WAIT_POLLS = 200000,
};

/* Ordered clock requests. Do not write
 * whole words from a saved snapshot: unrelated fields may change meanwhile. */
static const struct { uintptr_t addr; uint32_t mask; } clocks[] = {
    {0x300021b0u, 0x1110}, {0x30089080u, 1}, {0x30002260u, 0x11},
    {0x300022a4u, 0x10000}, {0x300b0038u, 2}, {0x300b0038u, 1},
    {0x30002270u, 1},
    {0x300b0000u, 8}, {0x300b0000u, 16}, {0x300b0000u, 32},
    {0x300b0000u, 4}, {0x300b0000u, 2}, {0x300b0000u, CLOCK_GATE},
};
#define CLOCK_STEPS (sizeof clocks / sizeof clocks[0])

static uint32_t changed[CLOCK_STEPS];
static uint32_t ctrl, last, ms, frac, stuck;
static bool time_ready, touched, prepared;

#define drain_writes m1_cpu_drain_write_buffer

/* Mask only across a single clock RMW, never across a poll or wait. This
 * prevents local preemption of the RMW, not writes by another bus master. */
static bool change_clock(unsigned i, bool restore)
{
    const uintptr_t addr = clocks[i].addr;
    const uint32_t mask = clocks[i].mask;
    const m1_irq_state_t prev = m1_cpu_irq_save();
    const uint32_t value = REG(addr);
    bool ok = false;
    /* Do not inherit an unexpected gate transition between preflight and
     * the final write: the caller's owner checks exclude clock state. */
    if (value != UINT32_MAX && (restore || addr != 0x300b0000u || !(value & CLOCK_GATE))) {
        if (!restore) changed[i] = mask & ~value;
        const uint32_t want = restore ? value & ~changed[i] : value | mask;
        if (want != value) {
            touched = true;
            REG(addr) = want;
            drain_writes();
        }
        const uint32_t got = REG(addr);
        const uint32_t expected = restore ? mask & ~changed[i] : mask;
        ok = got != UINT32_MAX && (got & mask) == expected;
    }
    m1_cpu_irq_restore(prev);
    return ok;
}

/* Inherited Timer5 profile: nominal 12 MHz, up/count-wrap at 12 million.
 * A full unobserved wrap or a rate change without a control change is not
 * detectable here. The software budget also assumes that MMIO reads return. */
static uint32_t step(void)
{
    if (!time_ready || state.fault) return 0;
    const uint32_t before = TIMER_CTRL;
    const uint32_t count = TIMER_COUNT;
    if (TIMER_CTRL != ctrl || before != ctrl) state.fault = 2;
    else if (count >= TIMER_PERIOD) state.fault = 3;
    else if (count == last && ++stuck >= STUCK_POLLS) state.fault = 4;
    if (state.fault) return 0;

    if (count != last) stuck = 0;
    const uint32_t dt = count >= last ? count - last : TIMER_PERIOD - last + count;
    last = count;
    frac += dt;
    if (frac >= TICKS_PER_MS) {
        ms += frac / TICKS_PER_MS;
        frac %= TICKS_PER_MS;
    }
    return dt;
}

static bool wait_ticks(uint32_t ticks)
{
    (void)step(); /* Establish a fresh baseline after the preceding action. */
    for (unsigned i = 0; i < WAIT_POLLS && !state.fault; ++i) {
        const uint32_t elapsed = step();
        if (elapsed >= ticks) return true;
        ticks -= elapsed;
    }
    if (!state.fault) state.fault = 5;
    return false;
}

static bool now_ms(void *ctx, uint32_t *out)
{
    (void)ctx;
    if (!out || !time_ready) return false;
    (void)step();
    if (state.fault) return false;
    *out=ms;
    return true;
}

static bool clock_on(void)
{
    const uint32_t value = CLOCK;
    return value != UINT32_MAX && (value & CLOCK_MASK) == CLOCK_MASK;
}

bool m1_usb_physical_clock_ok(void)
{
    (void)step();
    return prepared && !state.fault && clock_on();
}

/* Busy bits 0..4: START for each channel; bit 8: VDMA global enable;
 * bit 31: at least one all-ones read. No speculative VDMA ACK or abort. */
enum check_phase { INITIAL, DETACHED, STOPPED };
static bool sample_ip(m1_usb_sample_t *out, enum check_phase phase)
{
    const uint32_t main = USB(MAIN), phy = USB(PHY);
    const uint32_t status = USB(VDMA_STATUS), en = USB(VDMA_ENABLE);
    uint32_t busy = (en & 1u) << 8;
    if (main == UINT32_MAX || phy == UINT32_MAX || status == UINT32_MAX ||
        en == UINT32_MAX) busy |= UINT32_C(1) << 31;
    for (unsigned i = 0; i < 5; ++i) {
        const uint32_t v = USB(VDMA_EP0 + 8u * i);
        busy |= (v & 1u) << i;
        if (v == UINT32_MAX) busy |= UINT32_C(1) << 31;
    }
    *out=(m1_usb_sample_t){main,phy,status,busy};
    if (status || busy || (main & (SW_RESET|GLOBAL_IRQ_EN))) return false;
    if (phase==STOPPED) return !(main&CHIP_EN) && (phy&1u);
    /* Only the observed warm pair is admitted before reset. */
    if (phase==INITIAL && (main&CHIP_EN)) return main==0xf420u && phy==1u;
    return phase==INITIAL || (phy&1u);
}

bool m1_usb_physical_prepare(const m1_usb_access_t *ops)
{
    if (state.prepare || !ops || !ops->owner || !ops->attached ||
        !ops->owner() || !ops->attached()) return false;
    access=*ops;
    state.prepare = 1;
    state.before = CLOCK;
    ctrl = TIMER_CTRL;
    last = TIMER_COUNT;
    if (TIMER_CTRL != ctrl) { state.fault=2; return false; }
    state.timer_ctrl = ctrl;
    state.initial_count = last;
    if ((ctrl != 0xb71b0010u && ctrl != 0xb71b0050u) || last >= TIMER_PERIOD) {
        state.fault = 1;
        return false;
    }
    const uint32_t clock_before = state.before;
    if ((m1_cpu_read_cpsr() & 0xffu) != 0x13u || clock_before ||
        !active_owner_ok()) return false;
    time_ready = true;
    if (!wait_ticks(PROBE_TICKS) || !active_owner_ok() ||
        CLOCK != clock_before) return false;

    state.prepare = 2;
    for (unsigned i = 0; i < CLOCK_STEPS; ++i) {
        if (!active_owner_ok() || !change_clock(i, false)) return false;
    }
    const bool clock_settled = wait_ticks(SETTLE_TICKS);
    state.enabled = CLOCK;
    if (!clock_settled || !clock_on() || !active_owner_ok()) return false;

    state.prepare = 3;
    for (unsigned attempt=0;;++attempt) {
        if (!clock_on() || !active_owner_ok()) return false;
        bool idle=sample_ip(&state.initial,INITIAL);
        uint32_t m=state.initial.main, s=state.initial.status, b=state.initial.busy;
        branch_event(b>>31 ? 0x2f : 0x20u | ((m>>5)&1u) | ((m>>3)&2u));
        branch_event(0x30u | ((b>>8)&1u) | ((b&31u)?2u:0u) |
                     ((s&31u)?4u:0u) | ((s&0x1f0000u)?8u:0u));
        if (idle) break;
        /* Allow an inherited reset or transfer to finish on its own. */
        if (attempt>=10 || (b>>31) || (s&~31u) || !wait_ticks(SETTLE_TICKS)) return false;
    }
    if (!active_owner_ok()) return false;
    const bool warm=(state.initial.main&CHIP_EN)!=0;
    if (warm) {
        branch_event(0x24);
        if (!wait_ticks(SETTLE_TICKS) || !clock_on() || !active_owner_ok() ||
            !sample_ip(&state.final,INITIAL) || state.final.main!=state.initial.main ||
            state.final.phy!=state.initial.phy) return false;
    }
    state.prepare = 4;
    uint32_t phy = USB(PHY);
    if (phy == UINT32_MAX) return false;
    if (!(phy&1u)) USB(PHY) = phy | 1u;
    drain_writes();
    phy = USB(PHY);
    if (phy == UINT32_MAX || !(phy & 1u) || !active_owner_ok()) return false;

    if (!clock_on() || !sample_ip(&state.final,DETACHED)) return false;
    const uint32_t pre_reset = state.final.main;
    state.pre_main=pre_reset; state.pre_phy=state.final.phy; state.valid|=1;
    if (pre_reset!=state.initial.main || (warm && state.final.phy!=1u) ||
        !active_owner_ok() || !access.attached()) return false;
    branch_event(0x44);
    USB(MAIN) = (pre_reset & ~((uint32_t)GLOBAL_IRQ_EN)) | SW_RESET;
    drain_writes();
    uint32_t main;
    for (unsigned i=0;;++i) {
        if (!wait_ticks(SETTLE_TICKS) || !clock_on() || !active_owner_ok()) return false;
        main=USB(MAIN); state.final.main=main;
        state.reset_main=main; state.reset_phy=USB(PHY); state.valid|=2;
        if (main==UINT32_MAX) return false;
        if (!(main&SW_RESET)) { branch_event(i?0x41:0x40); break; }
        if (i==9) { branch_event(0x4f); return false; }
    }
    phy = USB(PHY);
    if (main == UINT32_MAX || phy == UINT32_MAX ||
        (main & (SW_RESET | GLOBAL_IRQ_EN))) return false;
    branch_event((main&CHIP_EN)?0x43:0x42);
    /* The reset may have restored the PHY register's reset value. */
    USB(PHY) = phy | 1u;
    drain_writes();
    if (!sample_ip(&state.final, DETACHED) || !active_owner_ok()) return false;
    state.final.main=state.final.phy=0;
    state.final.status=state.final.busy=0;
    prepared = true;
    branch_event(0x50);
    state.prepare = 5;
    return true;
}

bool m1_usb_physical_release(void)
{
    if (!touched) {
        if (state.release != 5) state.release = 1;
        return 1;
    }
    state.release = 2;
    /* Uncertain bring-up (including an active engine observed before reset)
     * must not be used as permission to remove clocks. Preserve isolation. */
    if (!prepared || !m1_usb_physical_clock_ok() || !active_owner_ok()) return 0;

    state.release = 3;
    if (!sample_ip(&state.final, STOPPED) || !wait_ticks(SETTLE_TICKS) ||
        !clock_on() || !active_owner_ok() || !sample_ip(&state.final, STOPPED)) return 0;

    state.release = 4;
    /* DCD is already stopped. Leave PHY soft-disconnected; do not reactivate
     * it to replay a pre-reset bit. This is not OEM device-register replay. */
    for (unsigned i = CLOCK_STEPS; i != 0; --i) {
        if (!active_owner_ok() || !change_clock(i - 1, true)) {
            state.restored = CLOCK;
            return 0;
        }
    }
    state.restored = CLOCK;
    if (!active_owner_ok() ||
        (state.restored & CLOCK_MASK) != (state.before & CLOCK_MASK)) return 0;
    time_ready = touched = prepared = false;
    state.release = 5;
    return 1;
}

static uint32_t read32(void *ctx,uint32_t off) {
    (void)ctx;
    return prepared && off<=VDMA_ENABLE && !(off&3u) ? USB(off) : UINT32_MAX;
}
static void write32(void *ctx,uint32_t off,uint32_t value) {
    (void)ctx;
    if (prepared && off<=VDMA_ENABLE && !(off&3u)) USB(off)=value;
}
static bool slot_valid(void *p,size_t n) {
    uintptr_t addr=(uintptr_t)p;
    return !(addr&31u) && addr>=0x40000000u && addr<=0x60000000u-512 && n==512;
}
static bool dma_map(void *ctx,void *p,size_t n,uint32_t *out) {
    (void)ctx;
    if (!out || !n || !slot_valid(p,n)) return false;
    *out=(uint32_t)(uintptr_t)p;
    return true;
}
static bool sync_slot(void *ctx,void *p,size_t n,bool device_reads) {
    (void)ctx; (void)device_reads;
    if (!slot_valid(p,n)) return false;
    drain_writes();
    return true;
}
static bool owned(void *ctx) {
    (void)ctx;
    return prepared && active_owner_ok() && access.attached() && clock_on();
}
static void barrier(void *ctx) { (void)ctx; drain_writes(); }
bool m1_usb_physical_hal(bm_fotg210_hal_t *out) {
    if (!out) return false;
    out->ctx=NULL; out->event=NULL;
    out->read32=read32; out->write32=write32; out->now_ms=now_ms;
    out->dma_map=dma_map; out->dma_prepare=sync_slot; out->dma_complete=sync_slot;
    out->barrier=barrier; out->owned=owned;
    return true;
}
