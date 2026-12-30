#ifndef BETTERM1_CARD_VERIFY_H
#define BETTERM1_CARD_VERIFY_H

#include "bsp/blockdev.h"

#ifdef __cplusplus
extern "C" {
#endif

enum card_verify_result {
    CARD_VERIFY_OK, CARD_VERIFY_ARGUMENT, CARD_VERIFY_BUSY, CARD_VERIFY_FORMAT,
    CARD_VERIFY_IO, CARD_VERIFY_MISSING, CARD_VERIFY_SIZE, CARD_VERIFY_CANCELLED
};

typedef struct {
    uint64_t device_bytes, data_bytes;
    uint32_t cluster_bytes, entries, file_bytes, sent;
} card_verify_report;

/* Borrowed buffers, synchronous. Nonzero return cancels the operation. */
typedef int (*card_verify_visit)(void *ctx, const char *name, uint32_t size, int directory);
typedef int (*card_verify_send)(void *ctx, uint32_t offset, const uint8_t *bytes, uint32_t count);

/* Caller serializes drive 0 and owns the initialized device throughout.
 * Select /BETTERM1/Fxxxxxxx.BIN by expected decimal size; see README.
 * Only CARD_VERIFY_OK commits the stream; discard partial data otherwise. */
int card_verify_run(blockdev_t *dev, uint32_t size, card_verify_report *report,
                    card_verify_visit visit, card_verify_send send, void *ctx);

#ifdef __cplusplus
}
#endif
#endif
