#ifndef M1_TOUCH_H
#define M1_TOUCH_H

#include <stdint.h>

enum { M1_TOUCH_BYTES = 18, M1_TOUCH_SLOTS = 3 };
enum { M1_TOUCH_DOWN = 1, M1_TOUCH_MOVE = 2, M1_TOUCH_UP = 3 };

typedef struct {
    uint16_t x, y;
    uint8_t id, state;
} m1_touch_point_t;

typedef struct {
    m1_touch_point_t slot[M1_TOUCH_SLOTS];
    uint8_t valid_mask; /* Includes UP. Not the number of fingers down. */
    uint8_t error_mask; /* One bit per rejected slot. */
} m1_touch_frame_t;

/* Exact length only. Returns 0 on decode (check error_mask), -1 on bad args. */
int m1_touch_decode(const uint8_t *raw, unsigned size, m1_touch_frame_t *frame);

/* Implementations must check transfer ownership and data-ready, never wait for
 * IRQ, and only consume one report. 0 = no report, 18 = complete, <0 = fault. */
typedef int (*m1_touch_read_fn)(unsigned bus, unsigned address7, unsigned reg,
                                uint8_t *dst, unsigned size);
enum { M1_TOUCH_BUSY = -2, M1_TOUCH_IO = -3 };
int m1_touch_poll(m1_touch_read_fn read_ready, int exclusive,
                  uint8_t raw[M1_TOUCH_BYTES], m1_touch_frame_t *frame);

#endif
