/* Private to the single-instance polling DCD. One shared DMA slot. */
static bool dma_start(unsigned ep, dma_kind_t kind, bool in, uint16_t len) {
    const uint32_t c = dma_ctrl(ep);
    const uint32_t stale = rd(VDMA_STATUS);
    if ((rd(c) & ACTIVE) != 0 || (stale & (DMA_DONE_MASK | DMA_ERROR_MASK)) != 0) {
        d.dma_error = true;
        fail_code(0xa4);
        return false;
    }
    const uint32_t start=time_now();
    if (d.fatal) return false;
    if (!hal.dma_prepare(hal.ctx, bounce, sizeof bounce, in)) {
        d.dma_error = true;
        fail_code(0xa4);
        return false;
    }
    wr(c, (rd(c) & UINT32_C(0xfe0000f8)) | ((uint32_t)len << 8) |
          (in ? DMA_IN : 0u));
    wr(c + 4u, d.arm_addr);
    order_cpu_writes();
    d.dma_ep = (uint8_t)ep;
    d.dma_len = len;
    d.dma_kind = kind;
    d.dma_since = start;
    wr(c, rd(c) | ACTIVE);
    return true;
}

static void xfer_complete(endpoint_t *e, uint8_t result) {
    const uint16_t n = e->done;
    e->phase = IDLE;
    e->buffer = NULL;
    dcd_event_xfer_complete(0, e->addr, n, result, false);
}

/* Hold the slot until completion matches, START clears and synchronization succeeds. */
static bool dma_release(uint32_t status) {
    const uint32_t bit = BIT(d.dma_ep);
    if (d.dma_error || (status & DMA_ERROR_MASK) != 0 ||
        (status & DMA_DONE_MASK) != bit || (rd(dma_ctrl(d.dma_ep)) & ACTIVE) != 0) {
        return false;
    }
    wr(VDMA_STATUS, status);
    order_cpu_writes();
    const bool device_reads = d.dma_kind == DMA_PACKET && (d.ep[d.dma_ep].addr & 0x80u) != 0;
    if ((rd(VDMA_STATUS) & (DMA_DONE_MASK | DMA_ERROR_MASK)) != 0 ||
        !hal.dma_complete(hal.ctx, bounce, sizeof bounce, device_reads)) {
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
        memcpy(last_setup, bounce, 8);
        read_end = false;
        trace_setup();
        d.ctrl_dir = bounce[0] & 0x80u;
        d.ctrl_length = (uint16_t)(bounce[6] | ((uint16_t)bounce[7] << 8));
        d.ctrl_done = 0;
        d.ctrl_valid = true;
        d.ctrl_started = false;
        if (bounce[0]==0x21 && bounce[1]==0x20 && d.ctrl_length!=7) {
            dcd_edpt_stall(0,0);
            return;
        }
        dcd_event_setup_received(0, bounce, false);
        return;
    }
    if ((e->addr & 0x80u) != 0 && ep != 0) {
        /* RAM-to-FIFO completion is not completion on the USB wire. */
        e->phase = WAIT_IN_DRAIN;
        return;
    }
    /* Do not deliver a truncated line coding to the class driver. */
    if (!ep && !e->addr && last_setup[0]==0x21 && last_setup[1]==0x20 && d.dma_len!=7) {
        dcd_edpt_stall(0,0);
        return;
    }
    if ((e->addr & 0x80u) == 0 && d.dma_len != 0) {
        memcpy(e->buffer + e->done, bounce, d.dma_len);
    }
    e->done = (uint16_t)(e->done + d.dma_len);
    if (ep == 0) d.ctrl_done = (uint16_t)(d.ctrl_done + d.dma_len);
    if (!ep && e->addr == 0x80 && d.ctrl_dir == 0x80 && d.ctrl_done <= d.ctrl_length)
        read_end = d.ctrl_done == d.ctrl_length || d.dma_len < e->mps;
    if (e->done == e->total || d.dma_len < e->mps) {
        xfer_complete(e, XFER_RESULT_SUCCESS);
    } else {
        e->phase = WAIT_PACKET;
    }
}

static void poll_endpoint(unsigned ep, uint32_t cx, uint32_t fifo) {
    endpoint_t *const e = &d.ep[ep];
    const bool in = (e->addr & 0x80u) != 0;
    if (e->phase == IDLE || e->halted) return;

    if (e->phase == WAIT_CX_END) {
        if ((cx & CX_END) != 0) {
            const uint32_t now=time_now();
            if (d.fatal) return;
            completion(timed_out(now, e->since, 2) ? 0xb1 : 0xb0);
            wr(CX_STATUS, cx & ~CX_END);
            d.ctrl_valid = false;
            xfer_complete(e, XFER_RESULT_SUCCESS);
        }
        return;
    }
    if (e->phase == WAIT_ZLP) {
        const uint32_t seen = rd(TX_ZLP);
        const uint32_t bit = BIT(ep - 1u);
        if ((seen & bit) != 0) {
            wr(TX_ZLP, seen & ~bit);
            wr(BUS_STATUS, BUS_TX_ZLP);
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
            const uint32_t reg = ep_mps(ep, e->addr);
            wr(TX_ZLP, rd(TX_ZLP) & ~bit);
            wr(reg, rd(reg) | EP_SEND_ZLP);
            e->phase = WAIT_ZLP;
            return;
        }
        if (n != 0) {
            for (unsigned i=0;i<=4;i++) if (rd(dma_ctrl(i))&ACTIVE) {
                d.dma_error=true;
                fail_code(0xa4);
                return;
            }
            memcpy(bounce, e->buffer + e->done, n);
        }
    } else if (ep == 0) {
        if ((cx & CX_OUT) == 0) return;
        n = (uint16_t)((rd(CX) >> 24) & 0x7fu);
    } else {
        const uint32_t seen = rd(RX_ZLP);
        const uint32_t bit = BIT(ep - 1u);
        const bool ready = (fifo & (3u << (2u * (ep - 1u)))) != 0;
        n = ready ? (uint16_t)(rd(FIFO_COUNT + 4u * (ep - 1u)) & MPS_MASK) : 0;
        if (n == 0 && (seen & bit) != 0) {
            wr(RX_ZLP, seen & ~bit);
            wr(BUS_STATUS, BUS_RX_ZLP);
            xfer_complete(e, XFER_RESULT_SUCCESS);
            return;
        }
        if (n == 0) return;
    }
    if (n > remaining || n > e->mps || n > SLOT_SIZE) {
        fail_code(0xa9);
        return;
    }
    e->packet = n;
    if (dma_start(ep, DMA_PACKET, in, n) && ep == 0) d.ctrl_started = true;
}
