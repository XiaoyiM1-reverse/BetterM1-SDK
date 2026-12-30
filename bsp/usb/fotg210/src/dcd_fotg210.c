#include "bsp/m1_fotg_dcd.h"
#include "bsp/m1_cdc_status.h"
#include "device/dcd.h"
#include "device/usbd.h"
#include "regs.h"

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

_Alignas(32) static uint8_t bounce[SLOT_SIZE];
static struct {
    endpoint_t ep[4];
    uint32_t dma_since, arm_addr;
    uint16_t ctrl_length, ctrl_done;
    uint8_t ctrl_dir, dma_ep;
    uint16_t dma_len;
    dma_kind_t dma_kind;
    bool live, polling, fatal, stop_failed, ctrl_valid, ctrl_started;
    bool setup_consumed, suspended, reset_pending, dma_error;
} d;
static bm_fotg210_hal_t hal;
static uint8_t last_setup[8];
static bool read_end, config_ready;
static unsigned software_count;

bool m1_fotg_bind(const bm_fotg210_hal_t *io) {
    if (d.live || d.stop_failed) return false;
    if (!io || !io->read32 || !io->write32 || !io->now_ms || !io->owned ||
        !io->dma_map || !io->dma_prepare || !io->dma_complete || !io->barrier) {
        memset(&hal,0,sizeof hal);
        return false;
    }
    hal=*io;
    return true;
}
static uint32_t rd(unsigned reg) { return hal.read32(hal.ctx, reg); }
static void wr(unsigned reg, uint32_t value) { hal.write32(hal.ctx, reg, value); }
static void order_cpu_writes(void) { hal.barrier(hal.ctx); }
static uint32_t time_now(void) {
    uint32_t now=0;
    if (!hal.now_ms || !hal.now_ms(hal.ctx,&now)) d.fatal=true;
    return now;
}
uint32_t tusb_time_millis_api(void) { return time_now(); }
static bool timed_out(uint32_t now,uint32_t start,uint32_t limit) { return now-start>=limit; }
static void observe(unsigned id,uint32_t a,uint32_t b,uint32_t c) {
    if (hal.event) hal.event(hal.ctx,id,a,b,c);
}
static void branch_event(unsigned id) { observe(id,0,0,0); }
static void completion(unsigned id) { branch_event(id); }
static uint32_t word(const uint8_t *p) {
    return p[0] | ((uint32_t)p[1]<<8) | ((uint32_t)p[2]<<16) | ((uint32_t)p[3]<<24);
}
static void trace_setup(void) { observe(M1_FOTG_SETUP,word(last_setup),word(last_setup+4),0); }
static void fail_code(unsigned code) {
    if (d.fatal) return;
    d.fatal=true;
    endpoint_t *e=&d.ep[0];
    uint32_t now=time_now();
    branch_event(code);
    observe(M1_FOTG_FAULT,code,software_count,e->addr | ((unsigned)e->phase<<8) |
            ((unsigned)d.dma_kind<<16) | (d.dma_kind ? (unsigned)d.dma_ep<<24 : 0));
    observe(M1_FOTG_FAULT_TIME,e->total | ((uint32_t)e->done<<16),e->since,now-e->since);
    observe(M1_FOTG_FAULT_SETUP,word(last_setup),word(last_setup+4),0);
    observe(M1_FOTG_FAULT_DMA,d.dma_kind ? d.dma_len : 0,d.dma_kind ? now-d.dma_since : 0,0);
    if (d.live) dcd_disconnect(0);
}
#define fail() fail_code(0xaa)
#include "core.inc"
#include "transfer.inc"

static uint8_t ctrl_status_ep(void) {
    return d.ctrl_length && d.ctrl_dir==0x80u ? 0 : 0x80u;
}
static unsigned status_blockers(uint32_t cx, bool write) {
    unsigned type=last_setup[0],req=last_setup[1];
    bool known=(type==0x80 && (req==6 || req==8)) || (type==0x81 && req==10) ||
               (type>=0x80 && type<=0x82 && req==0) ||
               (type==0xa1 && req==0x21 && d.ctrl_length==7 && d.ctrl_done==7);
    unsigned dar=rd(ADDRESS);
    unsigned mask=(!config_ready ? BIT(0):0) | (!d.ctrl_valid ? BIT(1):0) |
        (!write && (!read_end || !d.ctrl_length) ? BIT(2):0) | (!write && !known ? BIT(3):0) |
        (!tud_mounted() ? BIT(4):0) | (!(dar&AFTER_CONFIG) ? BIT(5):0) |
        (d.dma_kind!=DMA_NONE || d.dma_error || (rd(VDMA_EP0)&ACTIVE) ? BIT(6):0) |
        (rd(VDMA_STATUS) ? BIT(7):0) | (cx || rd(CX_STATUS) ? BIT(8):0) |
        ((rd(BUS_STATUS)&(BUS_RESET|BUS_SUSPEND)) ? BIT(9):0) |
        (dar==UINT32_MAX ? BIT(10):0) | ((write ? (d.ep[0].addr!=0x80 || d.ctrl_dir) : (d.ep[0].addr || !d.ctrl_dir)) ? BIT(11):0);
    observe(M1_FOTG_STATUS_CHECK,dar,mask,d.ctrl_done);
    return mask;
}
static bool commit_config(void) {
    bool enable=last_setup[2]==1;
    unsigned before=rd(ADDRESS);
    if (before==UINT32_MAX || last_setup[2]>1 || last_setup[3] || last_setup[4] ||
        last_setup[5] || d.ctrl_length || d.dma_kind!=DMA_NONE || d.dma_error ||
        (enable && (!d.ep[1].mps || !d.ep[2].mps || !d.ep[3].mps))) return false;
    unsigned want=m1_fotg_dar_config(before,enable);
    wr(ADDRESS,want);
    order_cpu_writes();
    unsigned after=rd(ADDRESS);
    observe(M1_FOTG_CONFIG,before,after,0);
    if (after==UINT32_MAX || ((after^want)&255u)) return false;
    config_ready=enable;
    branch_event(enable?0xc1:0xc0);
    return true;
}

bool dcd_m1_poll(void) {
    if (!d.live || d.fatal) return false;
    if (!d.polling) return true;
    uint32_t now=time_now();
    if (d.fatal) return false;
    uint32_t bus=rd(BUS_STATUS),cx=rd(CX_STATUS),status=rd(VDMA_STATUS),fifo=rd(FIFO_STATUS);
    observe(M1_FOTG_SAMPLE,bus,cx,status);
    bool setup=(cx&CX_SETUP)!=0;
    if (!setup) d.setup_consumed=false;
    if (bus&BUS_RESET) d.reset_pending=true;
    if (status&DMA_ERROR_MASK) {
        d.dma_error=true;
        fail_code(0xa5);
        return false;
    }
    if (d.dma_kind!=DMA_NONE) {
        bool preempt=setup && !d.setup_consumed && d.dma_ep==0;
        if (!d.dma_ep && !preempt && !d.reset_pending && (cx&(CX_FAIL|CX_ABORT))) {
            fail_code((cx&CX_FAIL)?0xa7:0xa8);
            return false; /* quiesce owns release; no delivery to TinyUSB */
        }
        consume_dma(status,d.reset_pending || preempt);
        if (d.dma_kind!=DMA_NONE && timed_out(now,d.dma_since,DMA_TIMEOUT)) fail_code(0xa3);
        return !d.fatal;
    }
    if (status&DMA_DONE_MASK) {
        d.dma_error=true;
        fail_code(0xa4);
        return false;
    }
    if (d.reset_pending) {
        wr(BUS_STATUS,BUS_RESET);
        reset_device();
        dcd_event_bus_reset(0,(rd(MAIN)&HIGH_SPEED) ? TUSB_SPEED_HIGH:TUSB_SPEED_FULL,false);
        return true;
    }
    if (bus&BUS_SUSPEND) {
        wr(BUS_STATUS,BUS_SUSPEND);
        if (!d.suspended) dcd_event_bus_signal(0,DCD_EVENT_SUSPEND,false);
        d.suspended=true;
    }
    if (bus&BUS_RESUME) {
        wr(BUS_STATUS,BUS_RESUME);
        if (d.suspended) dcd_event_bus_signal(0,DCD_EVENT_RESUME,false);
        d.suspended=false;
    }
    if (d.suspended) return true;
    if (setup && !d.setup_consumed) {
        if (d.ep[0].phase==WAIT_CX_END && (cx&CX_END) && !(cx&(CX_FAIL|CX_ABORT))) {
            completion(0xb0);
            xfer_complete(&d.ep[0],XFER_RESULT_SUCCESS);
        } else if (d.ep[0].phase!=IDLE) completion(0xb2);
        wr(CX_STATUS,cx&~(CX_END|CX_FAIL|CX_ABORT));
        d.ep[0]=(endpoint_t){ .mps=64 };
        d.ctrl_valid=false;
        wr(CX,rd(CX)&~CX_STALL);
        d.setup_consumed=dma_start(0,DMA_SETUP,false,8);
        return !d.fatal;
    }
    if ((cx&(CX_FAIL|CX_ABORT)) && d.ctrl_valid) {
        fail_code(cx&CX_FAIL ? 0xa7:0xa8);
        return false;
    }
    if ((cx&CX_END) && d.ep[0].phase==IDLE && !d.ctrl_valid && software_count) {
        wr(CX_STATUS,cx&~CX_END);
        branch_event(0xbc);
    }
    /* A bounded software retirement, not evidence of a wire ACK. */
    if (d.ep[0].phase==WAIT_CX_END && !(cx&CX_END)) {
        enum m1_cdc_status_kind kind=m1_cdc_status_classify(last_setup,0,d.ctrl_done);
        if ((kind || timed_out(now,d.ep[0].since,50)) && !status_blockers(cx,kind!=M1_CDC_STRICT)) {
            if (software_count<255) ++software_count;
            if (kind) branch_event(kind==M1_CDC_LINES ? 0xd1 : 0xd2);
            else completion(0xb3);
            d.ctrl_valid=false;
            xfer_complete(&d.ep[0],XFER_RESULT_SUCCESS);
            return !d.fatal;
        }
    }
    if (d.ep[0].phase!=IDLE && timed_out(now,d.ep[0].since,CONTROL_TIMEOUT) &&
        !(d.ep[0].phase==WAIT_CX_END && (cx&CX_END))) {
        fail_code(d.ep[0].phase==WAIT_CX_END ? 0xab : 0xa1);
        return false;
    }
    for (unsigned ep=0;ep<4 && !d.fatal && d.dma_kind==DMA_NONE;ep++) poll_endpoint(ep,cx,fifo);
    return !d.fatal;
}

bool dcd_init(uint8_t rhport,const tusb_rhport_init_t *rh_init) {
    uint32_t addr;
    if (rhport || !rh_init || rh_init->role!=TUSB_ROLE_DEVICE || rh_init->speed!=TUSB_SPEED_HIGH ||
        d.live || d.stop_failed || !hal.owned || !hal.owned(hal.ctx) ||
        !hal.dma_map(hal.ctx,bounce,sizeof bounce,&addr) || (addr&31u) ||
        addr>UINT32_MAX-(sizeof bounce-1u)) return false;
    memset(&d,0,sizeof d);
    software_count=0;
    read_end=false;
    memset(last_setup,0,sizeof last_setup);
    d.arm_addr=addr;
    for (unsigned i=0;i<=4;i++) {
        if (rd(dma_ctrl(i))&ACTIVE) { d.stop_failed=true; return false; }
    }
    if (rd(VDMA_STATUS) || (rd(VDMA_ENABLE)&1u)) { d.stop_failed=true; return false; }
    d.live=true;
    wr(PHY,rd(PHY)|PHY_UNPLUG);
    wr(MAIN,(rd(MAIN)|CHIP_EN)&~GLOBAL_IRQ_EN);
    wr(GROUP_MASK,7);
    wr(CX_MASK,0x3fu);
    wr(FIFO_MASK,0x000f00ffu);
    wr(BUS_MASK,0x7ffu);
    wr(VDMA_MASK,DMA_DONE_MASK|DMA_ERROR_MASK);
    for (unsigned i=0;i<=4;i++) {
        if (rd(dma_ctrl(i))&ACTIVE) {
            d.dma_error=true;
            fail();
            return false;
        }
    }
    uint32_t initial=rd(VDMA_STATUS);
    if (initial) { d.dma_error=true; fail_code(0xa4); return false; }
    wr(BUS_STATUS,rd(BUS_STATUS)&(BUS_RESET|BUS_SUSPEND|BUS_RESUME|BUS_TX_ZLP|BUS_RX_ZLP));
    wr(VDMA_ENABLE,rd(VDMA_ENABLE)|1u);
    order_cpu_writes();
    uint32_t enabled=rd(VDMA_ENABLE);
    if (enabled==UINT32_MAX || !(enabled&1u)) { fail_code(0xa4); return false; }
    reset_device();
    order_cpu_writes();
    uint32_t main=rd(MAIN),phy=rd(PHY);
    observe(M1_FOTG_PRE_CONNECT,main,phy,0);
    if (!hal.owned(hal.ctx) || (main&0x34u)!=CHIP_EN || phy==UINT32_MAX || !(phy&PHY_UNPLUG)) return false;
    dcd_connect(0);
    order_cpu_writes();
    main=rd(MAIN); phy=rd(PHY);
    observe(M1_FOTG_POST_CONNECT,main,phy,0);
    return (main&0x34u)==CHIP_EN && !(phy&PHY_UNPLUG);
}

bool dcd_m1_quiesce(void) {
    if (d.stop_failed) return false;
    if (!d.live) return true;
    dcd_disconnect(0);
    d.polling=false;
    uint32_t begin=0;
    if (!hal.now_ms(hal.ctx,&begin)) { d.stop_failed=d.fatal=true; return false; }
    unsigned budget=STOP_POLLS;
    while (d.dma_kind!=DMA_NONE && budget--) {
        if (dma_release(rd(VDMA_STATUS))) break;
        uint32_t now;
        if (!hal.now_ms(hal.ctx,&now) || timed_out(now,begin,STOP_TIMEOUT)) break;
    }
    bool quiet=!d.dma_error && d.dma_kind==DMA_NONE && !(rd(VDMA_STATUS)&(DMA_DONE_MASK|DMA_ERROR_MASK));
    for (unsigned i=0;i<=4;i++) quiet=quiet && !(rd(dma_ctrl(i))&ACTIVE);
    if (!quiet) {
        d.stop_failed=d.fatal=true;
        return false;
    }
    for (unsigned ep=1;ep<4;ep++) close_data_endpoint(ep);
    wr(CX,rd(CX)|CX_CLEAR);
    wr(VDMA_ENABLE,rd(VDMA_ENABLE)&~1u);
    wr(MAIN,rd(MAIN)&~CHIP_EN);
    order_cpu_writes();
    if ((rd(MAIN)&CHIP_EN) || (rd(VDMA_ENABLE)&1u)) {
        d.stop_failed=d.fatal=true;
        return false;
    }
    d.live=false;
    return true;
}
bool dcd_deinit(uint8_t rhport) { return rhport==0 && dcd_m1_quiesce(); }
void dcd_int_handler(uint8_t rhport) { (void)rhport; }
void dcd_int_enable(uint8_t rhport) { if (!rhport) d.polling=true; }
void dcd_int_disable(uint8_t rhport) { if (!rhport) d.polling=false; }
void dcd_connect(uint8_t rhport) {
    if (!rhport && d.live && !d.fatal) {
        order_cpu_writes();
        wr(PHY,rd(PHY)&~PHY_UNPLUG);
    }
}
void dcd_disconnect(uint8_t rhport) {
    if (!rhport && d.live) {
        wr(PHY,rd(PHY)|PHY_UNPLUG);
        order_cpu_writes();
    }
}
void dcd_remote_wakeup(uint8_t rhport) { (void)rhport; }
void dcd_sof_enable(uint8_t rhport,bool en) { (void)rhport; (void)en; }
bool dcd_edpt_xfer(uint8_t rhport,uint8_t addr,uint8_t *buffer,uint16_t length,bool is_isr) {
    unsigned ep=ep_index(addr);
    if (rhport || is_isr || !d.live || d.fatal || ep>=4 || !d.ep[ep].mps ||
        d.ep[ep].halted || d.ep[ep].phase!=IDLE || (length && !buffer)) return false;
    if (!ep && (!d.ctrl_valid || length>d.ep[0].mps || (addr==ctrl_status_ep() ? length!=0 :
        (!d.ctrl_length || length>d.ctrl_length-d.ctrl_done)))) return false;
    endpoint_t *e=&d.ep[ep];
    e->buffer=buffer;
    e->addr=addr;
    e->total=length;
    e->done=0;
    e->since=time_now();
    if (d.fatal) return false;
    e->phase=WAIT_PACKET;
    if (!ep && addr==ctrl_status_ep()) {
        if (!last_setup[0] && last_setup[1]==TUSB_REQ_SET_CONFIGURATION && !commit_config()) {
            fail_code(0xcf);
            return false;
        }
        e->phase=WAIT_CX_END;
        wr(CX_STATUS,rd(CX_STATUS)&~CX_END);
        wr(CX,rd(CX)|CX_DONE);
    }
    return true;
}
void dcd_set_address(uint8_t rhport,uint8_t address) {
    if (rhport || !d.live || d.fatal) return;
    if (address>127 || !d.ctrl_valid || d.ctrl_length || d.ep[0].phase!=IDLE) {
        dcd_edpt_stall(rhport,0x80);
        return;
    }
    wr(ADDRESS,(rd(ADDRESS)&~UINT32_C(0x7f))|address);
    branch_event(0x72);
    if (!dcd_edpt_xfer(rhport,0x80,NULL,0,false)) fail();
}
void dcd_edpt0_status_complete(uint8_t rhport,const tusb_control_request_t *request) {
    if (!rhport && d.live && !d.fatal && request && !request->bmRequestType &&
        request->bRequest==TUSB_REQ_SET_CONFIGURATION) branch_event(0xc4);
}
#ifndef TUP_DCD_EDPT_CLOSE_API
bool dcd_edpt_iso_alloc(uint8_t rhport,uint8_t addr,uint16_t size) {
    (void)rhport; (void)addr; (void)size;
    return false;
}
bool dcd_edpt_iso_activate(uint8_t rhport,const tusb_desc_endpoint_t *desc) {
    (void)rhport; (void)desc;
    return false;
}
#endif
