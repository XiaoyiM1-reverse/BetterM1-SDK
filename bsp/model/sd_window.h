#ifndef MODEL_SD_WINDOW_H
#define MODEL_SD_WINDOW_H
#include <stdint.h>

/* Ordered observations, not an atomic register dump. */
struct sd_snapshot {
    uint32_t first, src, dma, present, host, clock, caps, last;
};
enum sd_window_kind {
    WINDOW_UNKNOWN, WINDOW_CHANGED, WINDOW_OUTSIDE, WINDOW_ZERO, WINDOW_VISIBLE
};
struct sd_observation {
    /* Only meaningful for WINDOW_VISIBLE. Zero Hz means undetermined. */
    uint32_t read_active, dma_available, width, high_speed, estimated_hz;
};
/* Offline only. Neither visibility nor DMA availability grants ownership. */
enum sd_window_kind sd_observe(const struct sd_snapshot *s, struct sd_observation *out);
#endif
