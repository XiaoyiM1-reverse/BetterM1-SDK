#include "betterm1/crash.h"

_Static_assert(sizeof(bm_crash_record_t) == 80, "crash wire size");

static void put32(volatile uint8_t *dst, uint32_t v)
{
    for (unsigned i = 0; i < 4; ++i) {
        dst[i] = (uint8_t)(v >> (8u * i));
    }
}

int bm_crash_capture(volatile bm_crash_record_t *slot,
                     const bm_crash_identity_t *identity, const bm_crash_frame_t *frame)
{
    if (!slot || !identity || !frame || slot->bytes[0] ||
        frame->kind < BM_CRASH_UNDEFINED || frame->kind > BM_CRASH_DATA_ABORT) {
        return 0;
    }
    volatile uint8_t *p = slot->bytes;
    p[0] = 1; /* busy, not a committed record */
    p[1] = 'M'; p[2] = 'C'; p[3] = 'R';
    put32(p + 4, (BM_CRASH_SIZE << 16) | 1u);
    for (unsigned i = 0; i < 32; ++i) {
        p[8 + i] = identity->build_id[i];
    }
    put32(p + 40, identity->session_id);
    put32(p + 44, frame->kind);
    put32(p + 48, frame->pc);
    put32(p + 52, frame->lr);
    put32(p + 56, frame->sp);
    put32(p + 60, frame->cpsr);
    put32(p + 64, frame->fsr);
    put32(p + 68, frame->far);
    put32(p + 72, 0); /* reserved */
    uint32_t crc = UINT32_MAX;
    for (unsigned i = 4; i < BM_CRASH_SIZE - 4; ++i) {
        crc ^= p[i];
        for (unsigned bit = 0; bit < 8; ++bit) {
            crc = (crc >> 1) ^ ((crc & 1u) ? 0xedb88320u : 0u);
        }
    }
    put32(p + 76, ~crc);
    p[0] = 'B';
    return 1;
}
