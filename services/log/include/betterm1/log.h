#ifndef BETTERM1_LOG_H
#define BETTERM1_LOG_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#ifndef BETTERM1_LOG_CAPACITY
#define BETTERM1_LOG_CAPACITY 256u
#endif

typedef void (*betterm1_log_sink_fn)(const char *data, size_t size, void *ctx);
/* Copy an accepted prefix synchronously; return its length, or zero if busy. */
typedef size_t (*betterm1_log_try_sink_fn)(const char *data, size_t size, void *ctx);

/* Initialize the bounded, byte-oriented EasyLogger adapter. */
void betterm1_log_init(betterm1_log_sink_fn sink, void *ctx);
/* Non-blocking single-producer write. Returns bytes accepted (0 on full). */
size_t betterm1_log_write(const void *data, size_t size);
/* Drain queued bytes to the sink; call from the consumer/main loop. */
size_t betterm1_log_drain(void);
/* Offer one contiguous span to sink, independently of the sink set by init.
 * Serialize all calls; neither sink may reenter or retain the data pointer. */
size_t betterm1_log_try_drain(betterm1_log_try_sink_fn sink, void *ctx, size_t budget);
/* Number of whole writes dropped for insufficient space, modulo 2^32. */
uint32_t betterm1_log_dropped(void);

#ifdef __cplusplus
}
#endif
#endif
