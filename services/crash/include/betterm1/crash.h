#ifndef BETTERM1_CRASH_H
#define BETTERM1_CRASH_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

enum { BM_CRASH_SIZE = 80, BM_CRASH_UNDEFINED = 1,
       BM_CRASH_PREFETCH_ABORT = 2, BM_CRASH_DATA_ABORT = 3 };

typedef struct {
    uint8_t build_id[32]; /* Binary SHA-256 of deployed ELF, supplied at launch. */
    uint32_t session_id;
} bm_crash_identity_t;

typedef struct {
    uint32_t kind, pc, lr, sp, cpsr, fsr, far;
} bm_crash_frame_t;

typedef struct { uint8_t bytes[BM_CRASH_SIZE]; } bm_crash_record_t;

/* Caller owns zeroed storage, immutable identity and pre-saved fault context.
 * Serialize all access, including nested faults. PC is the fault instruction
 * (not exception LR); LR, SP and CPSR belong to the interrupted context.
 * Returns 1 on capture, 0 for bad arguments or an occupied first-fault slot. */
int bm_crash_capture(volatile bm_crash_record_t *slot,
                     const bm_crash_identity_t *identity, const bm_crash_frame_t *frame);

#ifdef __cplusplus
}
#endif
#endif
