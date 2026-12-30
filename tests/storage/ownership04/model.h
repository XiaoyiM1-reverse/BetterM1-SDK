#ifndef OWNERSHIP04_MODEL_H
#define OWNERSHIP04_MODEL_H

/* Pure trace checker, one serialized object per simulated host. No SDK handles. */
enum client { NONE, CARD_VERIFY, DEV_FS };
enum phase { FREE, RESERVED, HELD, BOUND, MOUNTED, ACTIVE, DETACH, RETURNING, LOCKED };
enum result { OK, REJECT, FAILED, QUARANTINE };
enum event { REFUSED_UNCHANGED, UNCERTAIN, GRANTED, PREFLIGHT_FAIL, BIND,
             MOUNT_FAIL, MOUNT_OK, VERIFY_FAIL, DONE, UNMOUNT, UNBIND, RESTORE };
enum proof {
    PRODUCERS_STOPPED = 1, REQUEST_DRAINED = 2, DMA_IDLE = 4,
    IRQ_DRAINED = 8, CARD_IDLE = 16, RETURN_PLAN = 32, WRITE_APPROVED = 64,
    BASE = PRODUCERS_STOPPED | REQUEST_DRAINED | DMA_IDLE | IRQ_DRAINED |
           CARD_IDLE | RETURN_PLAN,
    HANDLES_CLOSED = 128, UNREGISTERED = 256, SYNCED = 512,
    DETACHED = 1024, VIEWS_RETIRED = 2048, HOST_RESTORED = 4096,
    OEM_CONFIRMED = 8192,
    RETURN_PROOF = VIEWS_RETIRED | HOST_RESTORED | OEM_CONFIRMED
};
struct session {
    enum phase phase;
    enum client client;
    unsigned ticket;
    enum result operation;
};

static enum result reserve(struct session *s, enum client c, unsigned ticket, unsigned proof)
{
    unsigned required = BASE | (c == DEV_FS ? WRITE_APPROVED : 0);
    if (s->phase != FREE || (c != CARD_VERIFY && c != DEV_FS) ||
        ticket <= s->ticket || (proof & required) != required) return REJECT;
    *s = (struct session){ RESERVED, c, ticket, OK };
    return OK;
}

static enum result lock_session(struct session *s)
{
    s->phase = LOCKED;
    return QUARANTINE;
}

static enum result step(struct session *s, enum client c, unsigned ticket,
                        enum event e, unsigned proof)
{
    if (c != s->client || ticket != s->ticket || s->phase == FREE ||
        s->phase == LOCKED) return REJECT;
    if (e == UNCERTAIN) return lock_session(s);
    switch (s->phase) {
    case RESERVED:
        if (e == REFUSED_UNCHANGED) {
            s->client = NONE;
            s->phase = FREE;
            return s->operation = FAILED;
        }
        if (e != GRANTED) return REJECT;
        s->phase = HELD;
        break;
    case HELD:
        if (e == PREFLIGHT_FAIL) {
            s->phase = RETURNING;
            return s->operation = FAILED;
        }
        if (e != BIND) return REJECT;
        s->phase = BOUND;
        break;
    case BOUND:
        if (e == MOUNT_FAIL) {
            s->phase = MOUNTED; /* immediate mount may have registered a work area */
            return s->operation = FAILED;
        }
        if (e != MOUNT_OK) return REJECT;
        s->phase = ACTIVE;
        break;
    case ACTIVE:
        if (e != VERIFY_FAIL && e != DONE) return REJECT;
        s->phase = MOUNTED;
        if (e == VERIFY_FAIL) return s->operation = FAILED;
        break;
    case MOUNTED: {
        unsigned need = HANDLES_CLOSED | UNREGISTERED | (c == DEV_FS ? SYNCED : 0);
        if (e != UNMOUNT) return REJECT;
        if ((proof & need) != need) return lock_session(s);
        s->phase = DETACH;
        break;
    }
    case DETACH:
        if (e != UNBIND) return REJECT;
        if (!(proof & DETACHED)) return lock_session(s);
        s->phase = RETURNING;
        break;
    case RETURNING:
        if (e != RESTORE) return REJECT;
        if ((proof & RETURN_PROOF) != RETURN_PROOF) return lock_session(s);
        s->phase = FREE;
        s->client = NONE;
        return s->operation;
    default: return REJECT;
    }
    return OK;
}
#endif
