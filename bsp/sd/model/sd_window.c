#include "sd_window.h"
#include "bsp/m1_sd.h"
#include "bsp/m1_dma.h"
#include "bsp/sdhci.h"

enum sd_window_kind sd_observe(const struct sd_snapshot *s, struct sd_observation *out)
{
    if (!out) return WINDOW_UNKNOWN;
    out->read_active = out->dma_available = 0;
    out->width = out->high_speed = out->estimated_hz = 0;
    if (!s || s->first == UINT32_MAX || s->last == UINT32_MAX ||
        s->dma == UINT32_MAX || s->src == UINT32_MAX || s->present == UINT32_MAX ||
        s->host == UINT32_MAX || s->clock == UINT32_MAX || s->caps == UINT32_MAX)
        return WINDOW_UNKNOWN;
    if (s->first != s->last) return WINDOW_CHANGED;
    uint32_t gate = s->first & 3u;
    uint32_t host_words = s->present | s->host | s->clock | s->caps;
    if (!gate && !host_words) return WINDOW_OUTSIDE;
    if (gate != 3u) return WINDOW_UNKNOWN;
    if (!host_words) return WINDOW_ZERO;

    out->read_active = (s->present >> 9) & 1u;
    out->dma_available = !!(s->dma & M1_DMA_AVAILABLE);
    out->width = (s->host & 32u) ? 8u : (s->host & 2u) ? 4u : 1u;
    out->high_speed = (s->host >> 2) & 1u;
    /* Reject reset, unlocked clocks, extended divider and generator modes. */
    if ((s->clock & (SDH_RESET | 0xe0u | SDH_CLOCK_ON)) == SDH_CLOCK_ON) {
        uint32_t hz = m1_sd_source_hz(s->caps, s->src);
        uint32_t d = (s->clock & SDH_DIV_MASK) >> SDH_DIV_SHIFT;
        out->estimated_hz = d ? hz / (2u * d) : hz;
    }
    return WINDOW_VISIBLE;
}
