#include "bsp/m1_usb.h"

typedef struct {
    bool (*start)(const m1_usb_io_t *, uint32_t);
    bool (*poll)(void);
    bool (*connected)(void);
    uint32_t (*read)(void *, uint32_t);
    uint32_t (*write)(const void *, uint32_t);
    bool (*stop)(void);
} instance_t;
