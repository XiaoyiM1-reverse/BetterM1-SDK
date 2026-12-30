/* Private single-instance controller operations. All register offsets are
 * relative to the device window and pass through the DCD's HAL. */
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

static void close_data_endpoint(unsigned ep) {
    const unsigned shift = 8u * (ep - 1u);
    const uint32_t count = FIFO_COUNT + 4u * (ep - 1u);
    wr(FIFO_CFG, rd(FIFO_CFG) & ~(UINT32_C(0x3f) << shift));
    wr(count, rd(count) | FIFO_CLEAR);
    d.ep[ep] = (endpoint_t){0};
}

/* Caller must first reclaim any DMA transfer; this is a device bus reset,
 * not a way to cancel a live transfer or transfer hardware ownership. */
static void reset_device(void) {
    config_ready = false;
    for (unsigned ep = 1; ep < 4; ++ep) close_data_endpoint(ep);
    d.ep[0] = (endpoint_t){ .mps = 64 };
    d.ctrl_valid = d.setup_consumed = d.suspended = d.reset_pending = false;
    wr(ADDRESS, rd(ADDRESS) & ~UINT32_C(0xff));
    wr(CX, (rd(CX) & ~CX_STALL) | CX_CLEAR);
    wr(CX_STATUS, rd(CX_STATUS) & ~(CX_END | CX_FAIL | CX_ABORT));
}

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
    const uint32_t val = (rd(p) & ~(MPS_MASK | EP_HALT | EP_SEND_ZLP | EP_TOGGLE_RESET)) | mps;
    wr(p, val | EP_TOGGLE_RESET);
    wr(p, val);
    wr(EP_MAP, (rd(EP_MAP) & ~(UINT32_C(0xf) << map_shift)) | (k << map_shift));
    wr(FIFO_MAP, (rd(FIFO_MAP) & ~(UINT32_C(0x3f) << fifo_shift)) |
                 ((ep | (in ? 0x10u : 0u)) << fifo_shift));
    wr(FIFO_CFG, (rd(FIFO_CFG) & ~(UINT32_C(0x3f) << fifo_shift)) |
                 ((kind == TUSB_XFER_INTERRUPT ? UINT32_C(0x23) : UINT32_C(0x22)) << fifo_shift));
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
    wr(ADDRESS, rd(ADDRESS) & ~AFTER_CONFIG);
    config_ready = false;
}

void dcd_edpt_stall(uint8_t rhport, uint8_t addr) {
    const unsigned ep = ep_index(addr);
    if (rhport != 0 || ep >= 4 || !d.live || d.fatal || !d.ep[ep].mps) return;
    if (d.dma_kind != DMA_NONE && d.dma_ep == ep) { fail(); return; }
    d.ep[ep].phase = IDLE;
    d.ep[ep].halted = true;
    d.ep[ep].buffer = NULL;
    if (ep == 0) {
        wr(CX, rd(CX) | CX_STALL);
        d.ctrl_valid = false;
    } else {
        const uint32_t p = ep_mps(ep, addr);
        const uint32_t count = FIFO_COUNT + 4u * (ep - 1u);
        wr(p, rd(p) | EP_HALT);
        wr(count, rd(count) | FIFO_CLEAR);
    }
}

void dcd_edpt_clear_stall(uint8_t rhport, uint8_t addr) {
    const unsigned ep = ep_index(addr);
    if (rhport != 0 || ep == 0 || ep >= 4 || !d.live || d.fatal || !d.ep[ep].mps) return;
    const uint32_t p = ep_mps(ep, addr);
    const uint32_t val = rd(p) & ~(EP_HALT | EP_TOGGLE_RESET);
    wr(p, val | EP_TOGGLE_RESET);
    wr(p, val);
    d.ep[ep].halted = false;
}
