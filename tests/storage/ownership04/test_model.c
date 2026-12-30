#include "model.h"
#include <stdio.h>
#include <stdlib.h>

#define CHECK(x) do { if (!(x)) { fprintf(stderr, "%d: %s\n", __LINE__, #x); exit(1); } } while (0)
#define STEP(e, p) step(&s, c, 1, e, p)

static void conflicts(struct session s)
{
    enum phase before = s.phase;
    CHECK(reserve(&s, CARD_VERIFY, 2, BASE) == REJECT);
    CHECK(reserve(&s, DEV_FS, 2, BASE | WRITE_APPROVED) == REJECT);
    CHECK(step(&s, s.client, 2, UNCERTAIN, 0) == REJECT);
    CHECK(step(&s, s.client == DEV_FS ? CARD_VERIFY : DEV_FS, 1, UNCERTAIN, 0) == REJECT);
    CHECK(s.phase == before);
    if (before != LOCKED) CHECK(step(&s, s.client, 1, UNCERTAIN, 0) == QUARANTINE);
    CHECK(step(&s, s.client, 1, RESTORE, RETURN_PROOF) == REJECT);
    CHECK(s.phase == LOCKED);
}

static void missing(struct session initial, enum event e, unsigned required)
{
    enum client c = initial.client;
    for (unsigned bit = 1; bit <= required; bit <<= 1) {
        if (!(bit & required)) continue;
        struct session s = initial;
        CHECK(STEP(e, required ^ bit) == QUARANTINE);
        CHECK(s.phase == LOCKED && s.operation == initial.operation);
        conflicts(s);
    }
}

static void run(enum client c, enum event outcome)
{
    struct session s = {0};
    unsigned need = BASE | (c == DEV_FS ? WRITE_APPROVED : 0);
    unsigned close = HANDLES_CLOSED | UNREGISTERED | (c == DEV_FS ? SYNCED : 0);
    enum result expected = outcome == DONE ? OK : FAILED;
    for (unsigned mask = 0; mask <= (BASE | WRITE_APPROVED); ++mask) {
        if ((mask & need) == need) continue;
        CHECK(reserve(&s, c, 1, mask) == REJECT);
        CHECK(s.phase == FREE && s.ticket == 0);
    }
    CHECK(reserve(&s, c, 1, need) == OK);
    conflicts(s);
    CHECK(STEP(BIND, 0) == REJECT);
    if (outcome == REFUSED_UNCHANGED) {
        CHECK(STEP(outcome, 0) == FAILED);
        CHECK(STEP(RESTORE, RETURN_PROOF) == REJECT);
    } else {
        CHECK(STEP(GRANTED, 0) == OK);
        conflicts(s);
        if (outcome == PREFLIGHT_FAIL) {
            CHECK(STEP(outcome, 0) == FAILED);
        } else {
            CHECK(STEP(BIND, 0) == OK);
            conflicts(s);
            if (outcome == MOUNT_FAIL) {
                CHECK(STEP(outcome, 0) == FAILED);
            } else {
                CHECK(STEP(MOUNT_OK, 0) == OK);
                conflicts(s);
                CHECK(STEP(RESTORE, RETURN_PROOF) == REJECT);
                CHECK(STEP(outcome, 0) == expected);
            }
            conflicts(s);
            CHECK(STEP(UNBIND, DETACHED) == REJECT);
            missing(s, UNMOUNT, close);
            CHECK(STEP(UNMOUNT, close) == OK);
            conflicts(s);
            missing(s, UNBIND, DETACHED);
            CHECK(STEP(UNBIND, DETACHED) == OK);
        }
        conflicts(s);
        missing(s, RESTORE, RETURN_PROOF);
        CHECK(STEP(RESTORE, RETURN_PROOF) == expected);
    }
    CHECK(s.phase == FREE && s.client == NONE && s.operation == expected);
    CHECK(reserve(&s, c, 1, need) == REJECT);
    CHECK(reserve(&s, c, 2, need) == OK);
    CHECK(STEP(GRANTED, 0) == REJECT && s.phase == RESERVED);
}

int main(void)
{
    const enum event outcomes[] = { REFUSED_UNCHANGED, PREFLIGHT_FAIL, MOUNT_FAIL, VERIFY_FAIL, DONE };
    for (size_t i = 0; i < sizeof outcomes / sizeof *outcomes; ++i) {
        run(CARD_VERIFY, outcomes[i]);
        run(DEV_FS, outcomes[i]);
    }
    printf("10 simulated paths + missing-proof and conflict checks; session=%zu bytes\n",
           sizeof(struct session));
    return 0;
}
