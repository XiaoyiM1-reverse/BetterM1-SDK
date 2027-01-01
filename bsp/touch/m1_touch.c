#include "m1_touch.h"

int m1_touch_decode(const uint8_t *raw, unsigned size, m1_touch_frame_t *frame)
{
    if (!raw || !frame || size != M1_TOUCH_BYTES) return -1;
    frame->valid_mask = frame->error_mask = 0;
    uint32_t seen = 0;
    for (unsigned i = 0; i < M1_TOUCH_SLOTS; ++i, raw += 6) {
        m1_touch_point_t *p = &frame->slot[i];
        p->x = p->y = p->id = p->state = 0;
        unsigned state = raw[0] & 7u;
        if (!state || raw[0] == 0xff) continue;
        unsigned id = raw[0] >> 3;
        unsigned x = ((unsigned)raw[1] << 4) | (raw[3] >> 4);
        unsigned y = ((unsigned)raw[2] << 4) | (raw[3] & 15u);
        if (state > M1_TOUCH_UP || x >= 720 || y >= 480 || (seen & (1u << id))) {
            frame->error_mask |= 1u << i;
            continue;
        }
        seen |= 1u << id;
        p->id = (uint8_t)id;
        p->state = (uint8_t)state;
        p->x = (uint16_t)x;
        p->y = (uint16_t)y;
        frame->valid_mask |= 1u << i;
    }
    return 0;
}

int m1_touch_poll(m1_touch_read_fn read_ready, int exclusive,
                  uint8_t raw[M1_TOUCH_BYTES], m1_touch_frame_t *frame)
{
    if (exclusive != 1) return M1_TOUCH_BUSY;
    if (!read_ready || !raw || !frame) return -1;
    int n = read_ready(1, 1, 0, raw, M1_TOUCH_BYTES);
    if (n == 0) return 0;
    if (n != M1_TOUCH_BYTES) return M1_TOUCH_IO;
    return m1_touch_decode(raw, M1_TOUCH_BYTES, frame) == 0 ? 1 : -1;
}
