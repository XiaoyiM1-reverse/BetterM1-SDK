#include "dcd_m1.h"
#include "device/dcd.h"
#include "bsp/m1_fotg210.h"

/* Board preparation must independently establish exclusive ownership, PHY,
 * IRQ routing and a running timebase. This opt-in additionally attests the
 * M1-specific DMA address, visibility, completion and teardown assumptions
 * listed in README.md. The ordinary build does not touch USB MMIO. */
#ifndef M1_DCD_EXPERIMENTAL_ALIAS
#define M1_DCD_EXPERIMENTAL_ALIAS 0
#endif

#define BIT(n) (UINT32_C(1) << (n))
#define USB_BASE UINT32_C(0x21000000)
#define USB(r) (*(volatile uint32_t *)(uintptr_t)(USB_BASE + (uint32_t)(r)))
enum {
    MAIN = 0x100, ADDRESS = M1_FOTG_DAR, PHY = 0x114, CX = M1_FOTG_CX,
    GROUP_MASK = 0x130, CX_MASK = 0x134, FIFO_MASK = 0x138,
    BUS_MASK = 0x13c, CX_STATUS = 0x144, FIFO_STATUS = 0x148,
    BUS_STATUS = 0x14c, RX_ZLP = 0x150, TX_ZLP = 0x154,
    IN_MPS = 0x15c, OUT_MPS = 0x17c, EP_MAP = 0x1a0,
    FIFO_MAP = 0x1a8, FIFO_CFG = 0x1ac, FIFO_COUNT = 0x1b0,
    VDMA_EP0 = 0x300, VDMA_FIFO0 = 0x308, VDMA_STATUS = 0x328,
    VDMA_MASK = 0x32c, VDMA_ENABLE = 0x330,
};
enum {
    CHIP_EN = BIT(5), HIGH_SPEED = BIT(6), GLOBAL_IRQ_EN = BIT(2),
    PHY_UNPLUG = BIT(0), AFTER_CONFIG = BIT(7),
    CX_DONE = BIT(0), CX_STALL = BIT(2), CX_CLEAR = BIT(3),
    CX_SETUP = BIT(0), CX_IN = BIT(1), CX_OUT = BIT(2),
    CX_END = BIT(3), CX_FAIL = BIT(4), CX_ABORT = BIT(5),
    BUS_RESET = BIT(0), BUS_SUSPEND = BIT(1), BUS_RESUME = BIT(2),
    BUS_TX_ZLP = BIT(5), BUS_RX_ZLP = BIT(6),
    EP_HALT = BIT(11), EP_TOGGLE_RESET = BIT(12), EP_SEND_ZLP = BIT(15),
    FIFO_CLEAR = BIT(12), MPS_MASK = 0x7ff,
    ACTIVE = BIT(0), DMA_IN = BIT(1), DMA_DONE_MASK = 0x1f,
    DMA_ERROR_MASK = 0x1f0000,
    SLOT_SIZE = 512, DMA_TIMEOUT = 100, CONTROL_TIMEOUT = 1000,
    STOP_TIMEOUT = 100, STOP_POLLS = 200000,
};

typedef enum { IDLE, WAIT_PACKET, WAIT_IN_DRAIN, WAIT_ZLP, WAIT_CX_END } phase_t;
typedef enum { DMA_NONE, DMA_SETUP, DMA_PACKET } dma_kind_t;
typedef struct {
    uint8_t *buffer;
    uint32_t since;
    uint16_t mps, total, done, packet;
    uint8_t addr;
    phase_t phase;
    bool halted;
} endpoint_t;

/* Only accessed at its RW, non-cacheable VMA; wholly owned cache lines. */
_Alignas(32) static uint8_t bounce[SLOT_SIZE];
static struct {
    endpoint_t ep[4];
    uint32_t dma_since;
    uint32_t arm_addr;
    uint16_t ctrl_length, ctrl_done;
    uint8_t ctrl_dir, dma_ep;
    uint16_t dma_len;
    dma_kind_t dma_kind;
    bool live, polling, fatal, stop_failed, ctrl_valid, ctrl_started;
    bool setup_consumed, suspended, reset_pending, dma_error;
} d;

static uint32_t time_now(void) { return tusb_time_millis_api(); }

#ifdef HOSTED_ACTIVE
extern volatile uint32_t gate_report[];
extern void branch_event(unsigned);
static uint8_t last_setup[8];
static bool read_end;
static unsigned history, software_count;
/* After configuration reuse the nine snapshot words: four SETUPs, newest
 * first, plus saturating completion counters. Fatal diagnostics take priority. */
static void trace_setup(void) {
    volatile uint32_t *p=gate_report+95;
    if (!history && !gate_report[55]) return;
    if (!history) {
        for (unsigned i=1;i<9;i++) p[i]=0;
        p[0]=0xd8000000u;
    }
    for (unsigned i=8;i>2;--i) p[i]=p[i-2];
    for (unsigned i=0;i<2;i++) {
        const uint8_t *s=last_setup+4*i;
        p[1+i]=s[0]|((unsigned)s[1]<<8)|((unsigned)s[2]<<16)|((unsigned)s[3]<<24);
    }
    if (history<4) ++history;
    p[0]=(p[0]&~7u)|history;
}
static void completion(unsigned path) {
    if (!history) return;
    unsigned shift=3+5*(path-0xb0);
    if (((gate_report[95]>>shift)&31u)!=31u) gate_report[95]+=1u<<shift;
    if (path!=0xb0) branch_event(path);
}
static void order_cpu_writes(void);
static bool config_ready;
#include "bsp/m1_cdc_status.h"
static unsigned status_blockers(uint32_t cx, bool write) {
    unsigned type=last_setup[0], req=last_setup[1];
    bool known=(type==0x80 && (req==6 || req==8)) || (type==0x81 && req==10) ||
           (type>=0x80 && type<=0x82 && req==0) ||
           (type==0xa1 && req==0x21 && d.ctrl_length==7 && d.ctrl_done==7);
    unsigned dar=USB(ADDRESS);
    unsigned mask=(!config_ready ? BIT(0):0) | (!d.ctrl_valid ? BIT(1):0) |
        (!write && (!read_end || !d.ctrl_length) ? BIT(2):0) | (!write && !known ? BIT(3):0) |
        (!gate_report[55] ? BIT(4):0) | (!(dar&AFTER_CONFIG) ? BIT(5):0) |
        (d.dma_kind!=DMA_NONE || d.dma_error || (USB(VDMA_EP0)&ACTIVE) ? BIT(6):0) |
        (USB(VDMA_STATUS) ? BIT(7):0) | (cx || USB(CX_STATUS) ? BIT(8):0) |
        ((USB(BUS_STATUS)&(BUS_RESET|BUS_SUSPEND)) ? BIT(9):0) |
        (dar==UINT32_MAX ? BIT(10):0) | ((write ? (d.ep[0].addr!=0x80 || d.ctrl_dir) : (d.ep[0].addr || !d.ctrl_dir)) ? BIT(11):0);
    gate_report[104]=(gate_report[104]&0xff00ffffu)|((dar&255u)<<16)|BIT(25);
    gate_report[105]=mask|((uint32_t)d.ctrl_done<<16);
    return mask;
}
/* DAR is a controller enable, not a status ACK. Only commit once the
 * stack has accepted configuration and queued its status IN. */
static bool commit_config(void) {
    const bool enable=last_setup[2]==1;
    const unsigned before=USB(ADDRESS);
    if (before==UINT32_MAX || last_setup[2]>1 || last_setup[3] || last_setup[4] ||
        last_setup[5] || d.ctrl_length || d.dma_kind!=DMA_NONE || d.dma_error ||
        (enable && (!d.ep[1].mps || !d.ep[2].mps || !d.ep[3].mps))) return false;
    const unsigned want=m1_fotg_dar_config(before,enable);
    USB(ADDRESS)=want;
    order_cpu_writes();
    const unsigned after=USB(ADDRESS);
    gate_report[104]=BIT(24)|(before&255u)|((after&255u)<<8);
    gate_report[105]=0;
    if (after==UINT32_MAX || ((after^want)&255u)) return false;
    config_ready=enable;
    branch_event(enable?0xc1:0xc0);
    return true;
}
/* Reuse the connection snapshots only after an anomaly. A subsequent
 * fatal event supersedes a deferred wait, preserving the defer count. */
static void diagnostic(unsigned code, uint32_t now) {
    volatile uint32_t *p = gate_report + 95;
    const endpoint_t *e = &d.ep[0];
    unsigned count = software_count;
    if ((p[0] >> 24) == 0xd7 && (p[0] & 255u) != 0xa2) return;
    if (code == 0xa2 && count < 255) ++count;
    branch_event(code);
    p[1] = e->addr | ((unsigned)e->phase << 8) | ((unsigned)d.dma_kind << 16) |
           (d.dma_kind ? (unsigned)d.dma_ep << 24 : 0u);
    p[2] = e->total | ((uint32_t)e->done << 16);
    p[3] = e->since;
    p[4] = now - e->since;
    for (unsigned i=0; i<2; ++i) {
        const uint8_t *s = last_setup + 4*i;
        p[5+i] = s[0] | ((unsigned)s[1]<<8) | ((unsigned)s[2]<<16) | ((unsigned)s[3]<<24);
    }
    p[7] = d.dma_kind ? d.dma_len : 0;
    p[8] = d.dma_kind ? now - d.dma_since : 0;
    p[0] = 0xd7000000u | (count << 8) | code;
}
#endif

static bool timed_out(uint32_t now, uint32_t since, uint32_t limit) {
    return (uint32_t)(now - since) >= limit;
}

static void order_cpu_writes(void) {
#if defined(__arm__) && !defined(__thumb__)
    const uint32_t zero = 0;
    __asm__ volatile("mcr p15, 0, %0, c7, c10, 4" :: "r"(zero) : "memory");
#else
    /* Non-ARM builds never admit the MMIO backend in dcd_init(). */
#endif
}

static uint32_t dma_ctrl(unsigned ep) {
    return ep == 0 ? VDMA_EP0 : VDMA_FIFO0 + 8u * (ep - 1u);
}

static uint32_t ep_mps(unsigned ep, uint8_t addr) {
    return ((addr & 0x80u) ? IN_MPS : OUT_MPS) + 4u * ep;
}

static unsigned ep_index(uint8_t addr) {
    switch (addr) {
    case 0x00: case 0x80: return 0;
    case 0x01: return 1;
    case 0x82: return 2;
    case 0x83: return 3;
    default: return 4;
    }
}

static uint8_t ctrl_status_ep(void) {
    return d.ctrl_length != 0 && d.ctrl_dir == 0x80u ? 0x00u : 0x80u;
}

static void fail_code(unsigned code) {
#ifdef HOSTED_ACTIVE
    if (!d.fatal) diagnostic(code, time_now());
#else
    (void)code;
#endif
    d.fatal = true;
    if (d.live) {
        USB(PHY) |= PHY_UNPLUG;
        order_cpu_writes();
    }
}
#define fail() fail_code(0xaa)

static void close_data_endpoint(unsigned ep) {
    const unsigned shift = 8u * (ep - 1u);
    USB(FIFO_CFG) &= ~(UINT32_C(0x3f) << shift);
    USB(FIFO_COUNT + 4u * (ep - 1u)) |= FIFO_CLEAR;
    d.ep[ep] = (endpoint_t){0};
}

static bool dma_start(unsigned ep, dma_kind_t kind, bool in, uint16_t len) {
    const uint32_t c = dma_ctrl(ep);
    const uint32_t stale = USB(VDMA_STATUS);
    if ((USB(c) & ACTIVE) != 0 || (stale & (DMA_DONE_MASK | DMA_ERROR_MASK)) != 0) {
        d.dma_error = true;
        fail_code(0xa4);
        return false;
    }
    USB(c) = (USB(c) & UINT32_C(0xfe0000f8)) | ((uint32_t)len << 8) |
             (in ? DMA_IN : 0u);
    USB(c + 4u) = d.arm_addr;
    order_cpu_writes();
    d.dma_ep = (uint8_t)ep;
    d.dma_len = len;
    d.dma_kind = kind;
    d.dma_since = time_now();
    USB(c) |= ACTIVE;
    return true;
}

static void xfer_complete(endpoint_t *e, uint8_t result) {
    const uint16_t n = e->done;
    e->phase = IDLE;
    e->buffer = NULL;
    dcd_event_xfer_complete(0, e->addr, n, result, false);
}

/* OEM ISR writes back the sampled status; retain it until START clears, so
 * a completion can never silently hand live DMA memory back to the CPU. */
static bool dma_release(uint32_t status) {
    const uint32_t bit = BIT(d.dma_ep);
    if (d.dma_error || (status & DMA_ERROR_MASK) != 0 ||
        (status & DMA_DONE_MASK) != bit || (USB(dma_ctrl(d.dma_ep)) & ACTIVE) != 0) {
        return false;
    }
    USB(VDMA_STATUS) = status;
    order_cpu_writes();
    if ((USB(VDMA_STATUS) & (DMA_DONE_MASK | DMA_ERROR_MASK)) != 0) {
        d.dma_error = true;
        fail_code(0xa4);
        return false;
    }
    d.dma_kind = DMA_NONE;
    return true;
}

static void consume_dma(uint32_t status, bool discard) {
    const dma_kind_t kind = d.dma_kind;
    const unsigned ep = d.dma_ep;
    endpoint_t *const e = &d.ep[ep];
    if (!dma_release(status) || discard) return;

    if (kind == DMA_SETUP) {
#ifdef HOSTED_ACTIVE
        memcpy(last_setup, bounce, 8);
        read_end = false;
        trace_setup();
#endif
        d.ctrl_dir = bounce[0] & 0x80u;
        d.ctrl_length = (uint16_t)(bounce[6] | ((uint16_t)bounce[7] << 8));
        d.ctrl_done = 0;
        d.ctrl_valid = true;
        d.ctrl_started = false;
        dcd_event_setup_received(0, bounce, false);
        return;
    }
    if ((e->addr & 0x80u) != 0 && ep != 0) {
        /* RAM-to-FIFO completion is not completion on the USB wire. */
        e->phase = WAIT_IN_DRAIN;
        return;
    }
    if ((e->addr & 0x80u) == 0 && d.dma_len != 0) {
        memcpy(e->buffer + e->done, bounce, d.dma_len);
    }
    e->done = (uint16_t)(e->done + d.dma_len);
    if (ep == 0) d.ctrl_done = (uint16_t)(d.ctrl_done + d.dma_len);
#ifdef HOSTED_ACTIVE
    if (!ep && e->addr==0x80 && d.ctrl_dir==0x80 && d.ctrl_done<=d.ctrl_length)
        read_end = d.ctrl_done==d.ctrl_length || d.dma_len<e->mps;
#endif
    if (e->done == e->total || d.dma_len < e->mps) {
        xfer_complete(e, XFER_RESULT_SUCCESS);
    } else {
        e->phase = WAIT_PACKET;
    }
}

static void reset_device(void) {
#ifdef HOSTED_ACTIVE
    config_ready=false;
#endif
    for (unsigned ep = 1; ep < 4; ++ep) close_data_endpoint(ep);
    d.ep[0] = (endpoint_t){ .mps = 64 };
    d.ctrl_valid = d.setup_consumed = d.suspended = d.reset_pending = false;
    USB(ADDRESS) &= ~UINT32_C(0xff);
    USB(CX) = (USB(CX) & ~CX_STALL) | CX_CLEAR;
    USB(CX_STATUS) &= ~(CX_END | CX_FAIL | CX_ABORT);
}

static void poll_endpoint(unsigned ep, uint32_t cx, uint32_t fifo) {
    endpoint_t *const e = &d.ep[ep];
    const bool in = (e->addr & 0x80u) != 0;
    if (e->phase == IDLE || e->halted) return;

    if (e->phase == WAIT_CX_END) {
        if ((cx & CX_END) != 0) {
#ifdef HOSTED_ACTIVE
            completion(timed_out(time_now(),e->since,2) ? 0xb1 : 0xb0);
#endif
            USB(CX_STATUS) = cx & ~CX_END; /* FOTG210-family W0C candidate */
            d.ctrl_valid = false;
            xfer_complete(e, XFER_RESULT_SUCCESS);
        }
        return;
    }
    if (e->phase == WAIT_ZLP) {
        const uint32_t seen = USB(TX_ZLP);
        const uint32_t bit = BIT(ep - 1u);
        if ((seen & bit) != 0) {
            USB(TX_ZLP) = seen & ~bit;
            USB(BUS_STATUS) = BUS_TX_ZLP;
            xfer_complete(e, XFER_RESULT_SUCCESS);
        }
        return;
    }
    if (e->phase == WAIT_IN_DRAIN) {
        if ((fifo & BIT(15u + ep)) != 0) {
            e->done = (uint16_t)(e->done + e->packet);
            if (e->done == e->total) xfer_complete(e, XFER_RESULT_SUCCESS);
            else e->phase = WAIT_PACKET;
        }
        return;
    }

    const uint16_t remaining = (uint16_t)(e->total - e->done);
    uint16_t n = remaining < e->mps ? remaining : e->mps;
    if (in) {
        if (ep != 0 && (fifo & BIT(15u + ep)) == 0) return;
        if (ep == 0 && d.ctrl_started && (cx & CX_IN) == 0) return;
        if (n == 0 && ep != 0) {
            const uint32_t bit = BIT(ep - 1u);
            USB(TX_ZLP) &= ~bit;
            USB(ep_mps(ep, e->addr)) |= EP_SEND_ZLP;
            e->phase = WAIT_ZLP;
            return;
        }
        if (n != 0) memcpy(bounce, e->buffer + e->done, n);
    } else if (ep == 0) {
        if ((cx & CX_OUT) == 0) return;
        /* Faraday CX FIFO count candidate; validate short packets on M1. */
        n = (uint16_t)((USB(CX) >> 24) & 0x7fu);
    } else {
        const uint32_t seen = USB(RX_ZLP);
        const uint32_t bit = BIT(ep - 1u);
        const bool ready = (fifo & (3u << (2u * (ep - 1u)))) != 0;
        n = ready ? (uint16_t)(USB(FIFO_COUNT + 4u * (ep - 1u)) & MPS_MASK) : 0;
        if (n == 0 && (seen & bit) != 0) {
            USB(RX_ZLP) = seen & ~bit;
            USB(BUS_STATUS) = BUS_RX_ZLP;
            xfer_complete(e, XFER_RESULT_SUCCESS);
            return;
        }
        if (n == 0) return;
    }
    if (n > remaining || n > e->mps || n > SLOT_SIZE) {
        fail_code(0xa9); /* do not copy past the caller's buffer or reuse the FIFO */
        return;
    }
    e->packet = n;
    if (dma_start(ep, DMA_PACKET, in, n) && ep == 0) d.ctrl_started = true;
}

bool dcd_m1_poll(void) {
    if (!d.live || d.fatal) return false;
    if (!d.polling) return true;
    const uint32_t now = time_now();
    const uint32_t bus = USB(BUS_STATUS);
    const uint32_t cx = USB(CX_STATUS);
    const uint32_t status = USB(VDMA_STATUS);
    const uint32_t fifo = USB(FIFO_STATUS);
#ifdef HOSTED_ACTIVE
    extern volatile uint32_t gate_report[];
    gate_report[59]=bus; gate_report[60]=cx; gate_report[61]=status;
#endif
    const bool setup = (cx & CX_SETUP) != 0;

    if (!setup) d.setup_consumed = false;
    if ((bus & BUS_RESET) != 0) d.reset_pending = true;
    if ((status & DMA_ERROR_MASK) != 0) {
        d.dma_error = true;
        fail_code(0xa5);
    }
    if (d.fatal) return false;

    if (d.dma_kind != DMA_NONE) {
        const bool preempt = setup && !d.setup_consumed && d.dma_ep == 0;
        consume_dma(status, d.reset_pending || preempt);
        if (d.dma_kind != DMA_NONE && timed_out(now, d.dma_since, DMA_TIMEOUT)) fail_code(0xa3);
        /* Schedule at most one DMA action per poll. */
        return !d.fatal;
    }
    if ((status & DMA_DONE_MASK) != 0) {
        d.dma_error = true;
        fail_code(0xa4); /* stale completion with no software owner */
        return false;
    }
    if (d.reset_pending) {
        USB(BUS_STATUS) = BUS_RESET;
        reset_device();
        dcd_event_bus_reset(0, (USB(MAIN) & HIGH_SPEED) ? TUSB_SPEED_HIGH : TUSB_SPEED_FULL, false);
        return true;
    }
    if ((bus & BUS_SUSPEND) != 0) {
        USB(BUS_STATUS) = BUS_SUSPEND;
        if (!d.suspended) dcd_event_bus_signal(0, DCD_EVENT_SUSPEND, false);
        d.suspended = true;
    }
    if ((bus & BUS_RESUME) != 0) {
        USB(BUS_STATUS) = BUS_RESUME;
        if (d.suspended) dcd_event_bus_signal(0, DCD_EVENT_RESUME, false);
        d.suspended = false;
    }
    if (d.suspended) return true;

    if (setup && !d.setup_consumed) {
        if (d.ep[0].phase == WAIT_CX_END && (cx & CX_END) && !(cx & (CX_FAIL|CX_ABORT))) {
#ifdef HOSTED_ACTIVE
            completion(0xb0);
#endif
            xfer_complete(&d.ep[0], XFER_RESULT_SUCCESS);
        }
#ifdef HOSTED_ACTIVE
        else if (d.ep[0].phase!=IDLE) completion(0xb2);
#endif
        USB(CX_STATUS) = cx & ~(CX_END | CX_FAIL | CX_ABORT);
        d.ep[0] = (endpoint_t){ .mps = 64 };
        d.ctrl_valid = false;
        USB(CX) &= ~CX_STALL;
        d.setup_consumed = dma_start(0, DMA_SETUP, false, 8);
        return !d.fatal;
    }
    if ((cx & (CX_FAIL | CX_ABORT)) != 0 && d.ctrl_valid) {
        fail_code((cx & CX_FAIL) ? 0xa7 : 0xa8);
        return false;
    }
#ifdef HOSTED_ACTIVE
    /* Software retirement only, not evidence of a wire ACK. Re-sample
     * before retirement; leave racing events for the normal poll path. */
    if ((cx & CX_END) && d.ep[0].phase==IDLE && !d.ctrl_valid && software_count) {
        USB(CX_STATUS)=cx & ~CX_END;
        branch_event(0xbc);
    }
    if (d.ep[0].phase==WAIT_CX_END && !(cx&CX_END)) {
        enum m1_cdc_status_kind kind=m1_cdc_status_classify(last_setup,0,d.ctrl_done);
        /* First quiet poll after CX_DONE for validated CDC writes. A pending
         * SETUP takes precedence above; never ACK a replaced request. */
        if ((kind || timed_out(now,d.ep[0].since,50)) && !status_blockers(cx,kind!=M1_CDC_STRICT)) {
        if (software_count<255) ++software_count;
        if (kind) branch_event(kind==M1_CDC_LINES ? 0xd1 : 0xd2);
        else completion(0xb3);
        d.ctrl_valid=false;
        xfer_complete(&d.ep[0],XFER_RESULT_SUCCESS);
        return !d.fatal;
        }
    }
#endif
    if (d.ep[0].phase != IDLE && timed_out(now, d.ep[0].since, CONTROL_TIMEOUT) &&
        !(d.ep[0].phase==WAIT_CX_END && (cx&CX_END))) {
        fail_code(d.ep[0].phase == WAIT_CX_END ? 0xab : 0xa1);
        return false;
    }
    for (unsigned ep = 0; ep < 4 && !d.fatal && d.dma_kind == DMA_NONE; ++ep) {
        poll_endpoint(ep, cx, fifo);
    }
    return !d.fatal;
}

bool dcd_init(uint8_t rhport, const tusb_rhport_init_t *rh_init) {
#if defined(__arm__) && !defined(__thumb__)
    const bool arm_mode = true;
#else
    const bool arm_mode = false;
#endif
    const uintptr_t slot = (uintptr_t)bounce;
    if (!arm_mode || !M1_DCD_EXPERIMENTAL_ALIAS || rhport != 0 || !rh_init ||
        rh_init->role != TUSB_ROLE_DEVICE || rh_init->speed != TUSB_SPEED_HIGH ||
        d.live || d.stop_failed || (slot & 31u) != 0 || slot < UINT32_C(0x40000000) ||
        slot > UINT32_C(0x60000000) - sizeof bounce) return false;

    memset(&d, 0, sizeof d);
#ifdef HOSTED_ACTIVE
    history=software_count=0;
    read_end=false;
    memset(last_setup,0,sizeof last_setup);
#endif
    d.arm_addr = (uint32_t)slot;
    d.live = true;
    USB(PHY) |= PHY_UNPLUG;
    USB(MAIN) = (USB(MAIN) | CHIP_EN) & ~GLOBAL_IRQ_EN;
    USB(GROUP_MASK) = 7;
    USB(CX_MASK) = UINT32_C(0x3f);
    USB(FIFO_MASK) = UINT32_C(0x000f00ff);
    USB(BUS_MASK) = UINT32_C(0x000007ff);
    USB(VDMA_MASK) = DMA_DONE_MASK | DMA_ERROR_MASK;
    for (unsigned i = 0; i <= 4; ++i) {
        if ((USB(dma_ctrl(i)) & ACTIVE) != 0) {
            d.dma_error = true;
            fail(); /* pre-existing activity has no trustworthy owner */
            return false;
        }
    }
    const uint32_t initial_vdma = USB(VDMA_STATUS);
    if (initial_vdma != 0) USB(VDMA_STATUS) = initial_vdma;
    USB(BUS_STATUS) = USB(BUS_STATUS) & (BUS_RESET | BUS_SUSPEND | BUS_RESUME |
                                         BUS_TX_ZLP | BUS_RX_ZLP);
    USB(VDMA_ENABLE) |= 1u;
    reset_device();
#ifdef HOSTED_ACTIVE
    extern volatile uint32_t gate_report[];
    extern int active_owner_ok(void);
    extern int gate_attached(void);
    order_cpu_writes();
    gate_report[100]=USB(MAIN); gate_report[101]=USB(PHY); gate_report[95]|=4;
    if (!active_owner_ok() || !gate_attached() || (gate_report[100]&0x34u)!=CHIP_EN ||
        gate_report[101]==UINT32_MAX || !(gate_report[101]&PHY_UNPLUG)) return false;
#endif
    dcd_connect(0);
#ifdef HOSTED_ACTIVE
    order_cpu_writes();
    gate_report[102]=USB(MAIN); gate_report[103]=USB(PHY); gate_report[95]|=8;
    if ((gate_report[102]&0x34u)!=CHIP_EN || (gate_report[103]&PHY_UNPLUG)) return false;
#endif
    return true;
}

bool dcd_m1_quiesce(void) {
    if (d.stop_failed) return false;
    if (!d.live) return true;
    dcd_disconnect(0);
    d.polling = false;

    const uint32_t begin = time_now();
    unsigned budget = STOP_POLLS;
    while (d.dma_kind != DMA_NONE && budget-- != 0) {
        if (dma_release(USB(VDMA_STATUS))) break;
        if (timed_out(time_now(), begin, STOP_TIMEOUT)) break;
    }
    bool quiet = !d.dma_error && d.dma_kind == DMA_NONE &&
                 (USB(VDMA_STATUS) & (DMA_DONE_MASK | DMA_ERROR_MASK)) == 0;
    for (unsigned i = 0; i <= 4; ++i) quiet = quiet && (USB(dma_ctrl(i)) & ACTIVE) == 0;
    /* Fail closed. No speculative abort/reset and no release of RAM or PHY
     * power until the current command's completion and idle agree. */
    if (!quiet) {
        d.stop_failed = true;
        return false;
    }
    for (unsigned ep = 1; ep < 4; ++ep) close_data_endpoint(ep);
    USB(CX) |= CX_CLEAR;
    USB(VDMA_ENABLE) &= ~UINT32_C(1);
    USB(MAIN) &= ~CHIP_EN;
    order_cpu_writes();
    d.live = false;
    return true;
}

bool dcd_deinit(uint8_t rhport) { return rhport == 0 && dcd_m1_quiesce(); }
void dcd_int_handler(uint8_t rhport) { (void)rhport; } /* IRQ kept masked */
void dcd_int_enable(uint8_t rhport) { if (rhport == 0) d.polling = true; }
void dcd_int_disable(uint8_t rhport) { if (rhport == 0) d.polling = false; }
void dcd_connect(uint8_t rhport) {
    if (rhport == 0 && d.live && !d.fatal) {
        order_cpu_writes();
        USB(PHY) &= ~PHY_UNPLUG;
    }
}
void dcd_disconnect(uint8_t rhport) {
    if (rhport == 0 && d.live) {
        USB(PHY) |= PHY_UNPLUG;
        order_cpu_writes();
    }
}
void dcd_remote_wakeup(uint8_t rhport) { (void)rhport; }
void dcd_sof_enable(uint8_t rhport, bool en) { (void)rhport; (void)en; }

bool dcd_edpt_open(uint8_t rhport, const tusb_desc_endpoint_t *desc) {
    if (rhport != 0 || !d.live || d.fatal || !desc) return false;
    const uint8_t addr = desc->bEndpointAddress;
    const unsigned ep = ep_index(addr);
    const uint8_t kind = desc->bmAttributes.xfer;
    const uint16_t mps = tu_edpt_packet_size(desc);
    if (ep == 0 || ep >= 4 || d.ep[ep].mps != 0 || mps == 0 || mps > SLOT_SIZE ||
        kind != (ep == 3 ? TUSB_XFER_INTERRUPT : TUSB_XFER_BULK)) return false;

    const unsigned k = ep - 1u;
    const bool in = (addr & 0x80u) != 0;
    const unsigned map_shift = 8u * k + (in ? 0u : 4u);
    const unsigned fifo_shift = 8u * k;
    const uint32_t p = ep_mps(ep, addr);
    const uint32_t val = (USB(p) & ~(MPS_MASK | EP_HALT | EP_SEND_ZLP | EP_TOGGLE_RESET)) | mps;
    USB(p) = val | EP_TOGGLE_RESET;
    USB(p) = val;
    USB(EP_MAP) = (USB(EP_MAP) & ~(UINT32_C(0xf) << map_shift)) | (k << map_shift);
    USB(FIFO_MAP) = (USB(FIFO_MAP) & ~(UINT32_C(0x3f) << fifo_shift)) |
                   ((ep | (in ? 0x10u : 0u)) << fifo_shift);
    USB(FIFO_CFG) = (USB(FIFO_CFG) & ~(UINT32_C(0x3f) << fifo_shift)) |
                   ((kind == TUSB_XFER_INTERRUPT ? UINT32_C(0x23) : UINT32_C(0x22)) << fifo_shift);
    d.ep[ep] = (endpoint_t){ .mps = mps, .addr = addr };
    return true;
}

void dcd_edpt_close(uint8_t rhport, uint8_t addr) {
    const unsigned ep = ep_index(addr);
    if (rhport != 0 || ep == 0 || ep >= 4 || !d.live || d.fatal || !d.ep[ep].mps) return;
    if (d.dma_kind != DMA_NONE && d.dma_ep == ep) { fail(); return; }
    close_data_endpoint(ep);
}

void dcd_edpt_close_all(uint8_t rhport) {
    if (rhport != 0 || !d.live || d.fatal) return;
    if (d.dma_kind == DMA_PACKET && d.dma_ep != 0) { fail(); return; }
    for (unsigned ep = 1; ep < 4; ++ep) close_data_endpoint(ep);
    USB(ADDRESS) &= ~AFTER_CONFIG;
#ifdef HOSTED_ACTIVE
    config_ready=false;
#endif
}

bool dcd_edpt_xfer(uint8_t rhport, uint8_t addr, uint8_t *buffer, uint16_t length,
                   bool is_isr) {
    const unsigned ep = ep_index(addr);
    if (rhport != 0 || is_isr || !d.live || d.fatal || ep >= 4 ||
        !d.ep[ep].mps || d.ep[ep].halted || d.ep[ep].phase != IDLE ||
        (length != 0 && buffer == NULL)) return false;
    if (ep == 0 && (!d.ctrl_valid || length > d.ep[0].mps ||
                   (addr == ctrl_status_ep() ? length != 0 :
                    (d.ctrl_length == 0 || length > d.ctrl_length - d.ctrl_done)))) return false;

    endpoint_t *const e = &d.ep[ep];
    e->buffer = buffer;
    e->addr = addr;
    e->total = length;
    e->done = 0;
    e->since = time_now();
    e->phase = WAIT_PACKET;
    if (ep == 0 && addr == ctrl_status_ep()) {
#ifdef HOSTED_ACTIVE
        if (last_setup[0]==0 && last_setup[1]==TUSB_REQ_SET_CONFIGURATION && !commit_config()) {
            fail_code(0xcf);
            return false;
        }
#endif
        e->phase = WAIT_CX_END;
        USB(CX_STATUS) &= ~CX_END;
        USB(CX) |= CX_DONE;
    }
    return true;
}

void dcd_set_address(uint8_t rhport, uint8_t address) {
    if (rhport != 0 || !d.live || d.fatal) return;
    if (address > 127 || !d.ctrl_valid || d.ctrl_length != 0 || d.ep[0].phase != IDLE) {
        dcd_edpt_stall(rhport, 0x80);
        return;
    }
    /* OEM 2ECF40 writes address first, then 2EDD08(0) triggers CX_DONE.
     * Uses the IP's address latch; validated ACK on the prior address required. */
    USB(ADDRESS) = (USB(ADDRESS) & ~UINT32_C(0x7f)) | address;
#ifdef HOSTED_ACTIVE
    extern void branch_event(unsigned);
    branch_event(0x72);
#endif
    if (!dcd_edpt_xfer(rhport, 0x80, NULL, 0, false)) fail();
}

void dcd_edpt0_status_complete(uint8_t rhport, const tusb_control_request_t *request) {
    if (rhport != 0 || !d.live || d.fatal || !request) return;
    if (request->bmRequestType == 0 && request->bRequest == TUSB_REQ_SET_CONFIGURATION) {
#ifdef HOSTED_ACTIVE
        branch_event(0xc4); /* observe only: do not replay a stale write */
#else
        if (request->wValue != 0) USB(ADDRESS) |= AFTER_CONFIG;
        else USB(ADDRESS) &= ~AFTER_CONFIG;
#endif
    }
}

void dcd_edpt_stall(uint8_t rhport, uint8_t addr) {
    const unsigned ep = ep_index(addr);
    if (rhport != 0 || ep >= 4 || !d.live || d.fatal || !d.ep[ep].mps) return;
    if (d.dma_kind != DMA_NONE && d.dma_ep == ep) { fail(); return; }
    d.ep[ep].phase = IDLE;
    d.ep[ep].halted = true;
    d.ep[ep].buffer = NULL;
    if (ep == 0) {
        USB(CX) |= CX_STALL;
        d.ctrl_valid = false;
    } else {
        USB(ep_mps(ep, addr)) |= EP_HALT;
        USB(FIFO_COUNT + 4u * (ep - 1u)) |= FIFO_CLEAR;
    }
}

void dcd_edpt_clear_stall(uint8_t rhport, uint8_t addr) {
    const unsigned ep = ep_index(addr);
    if (rhport != 0 || ep == 0 || ep >= 4 || !d.live || d.fatal || !d.ep[ep].mps) return;
    const uint32_t p = ep_mps(ep, addr);
    const uint32_t val = USB(p) & ~(EP_HALT | EP_TOGGLE_RESET);
    USB(p) = val | EP_TOGGLE_RESET;
    USB(p) = val;
    d.ep[ep].halted = false;
}

#ifndef TUP_DCD_EDPT_CLOSE_API
bool dcd_edpt_iso_alloc(uint8_t rhport, uint8_t addr, uint16_t size) {
    (void)rhport; (void)addr; (void)size;
    return false;
}
bool dcd_edpt_iso_activate(uint8_t rhport, const tusb_desc_endpoint_t *desc) {
    (void)rhport; (void)desc;
    return false;
}
#endif
