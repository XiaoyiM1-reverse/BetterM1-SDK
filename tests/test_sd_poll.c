#include "sdhost_model.h"
#include "bsp/sd_poll.h"
#include "bsp/sd_probe.h"
#include "bsp/sd_trace.h"
#define CHECK(x) do { if (!(x)) return __LINE__; } while (0)

enum fault { NONE, BUSY, BAD_ECHO, NO_READY, SDSC, NOT_TRAN, CRC,
             NO_BUFFER, NO_DONE, LATE_CRC, STALE, CARD_ERROR, EMPTY_FIFO, REMOVED, DROP_CMD };
struct fake {
    struct model_sdhost host;
    uint32_t arg, response, status, block, pos, attempts, polls, writes;
    enum fault fault;
    int ready_first;
    uint8_t fifo[512];
};

static uint32_t read_reg(void *ctx, uint32_t off)
{
    struct fake *f = ctx;
    switch (off) {
    case 0x30: ++f->polls; return f->status;
    case 0x24: return f->fault == BUSY ? 2 :
                      ((f->status & 32) && f->fault != EMPTY_FIFO ? 0x800 : 0);
    case 0x10: return f->response;
    case 0x20: {
        if (f->pos >= 512 || (f->status & 32)) break;
        uint32_t word = 0;
        for (unsigned j = 0; j < 4; ++j)
            word |= (uint32_t)f->fifo[f->pos++] << (8*j);
        if (f->pos == 512 && f->fault != NO_DONE)
            f->status |= f->fault == LATE_CRC ? 0x208002 : 2;
        return word;
    }
    }
    f->status = 0x8000;
    return 0;
}

static void write_reg(void *ctx, uint32_t off, uint32_t value)
{
    struct fake *f = ctx;
    ++f->writes;
    switch (off) {
    case 4: f->block = value; return;
    case 8: f->arg = value; return;
    case 0x30: f->status &= ~value; return;
    case 12: break;
    default: f->status = 0x8000; return;
    }
    unsigned cmd = value >> 24;
    struct model_sd_command request = {cmd, f->arg, 0, f->fifo};
    f->response = 0;
    f->status = 1;
    switch (cmd) {
    case 0: if (f->fault == DROP_CMD) f->status = 0; break;
    case 8: f->response = f->fault == BAD_ECHO ? 0 : 0x1aa; break;
    case 55: f->response = 32; break;
    case 41:
        if (value != 0x29020000 || f->arg != 0x40ff8000) goto error;
        if ((++f->attempts == 1 && !f->ready_first) || f->fault == NO_READY) {
            if (!f->host.app_pending) goto error;
            f->host.app_pending = 0;
            return;
        }
        f->response = f->fault == SDSC ? 0x80ff8000 : 0xc0ff8000;
        break;
    case 2: break;
    case 3: f->response = 0xabcd0000; break;
    case 7: case 13:
        if (f->arg != 0xabcd0000) goto error;
        if (cmd == 7) f->status |= 2;
        else f->response = f->fault == NOT_TRAN ? 0x700 : 0x900;
        break;
    case 17:
        if (value != 0x113a0010 || f->block != 0x10200) goto error;
        f->pos = 0;
        if (f->fault == CRC) f->status |= 0x28000;
        if (f->fault == REMOVED) f->status |= 0x80;
        if (f->fault == CARD_ERROR) f->response = 0x80000000;
        if (f->fault != NO_BUFFER) f->status |= 32;
        break;
    default: goto error;
    }
    if (model_sdhost_step(&f->host, &request) == MODEL_SD_OK) return;
error:
    f->status = 0x8000;
}

struct fixture {
    struct fake f;
    int grant, fail_restore, acquired, restored;
    struct sd_probe_bus *bus;
    const uint8_t *ref;
    unsigned accesses, nested;
    int owned, violation;
};

static uint32_t probe_read(void *ctx, uint32_t off)
{
    struct fixture *t = ctx;
    if (!t->owned || t->bus->state != SD_PROBE_BUSY) t->violation = 1;
    ++t->accesses;
    return read_reg(&t->f, off);
}

static void probe_write(void *ctx, uint32_t off, uint32_t value)
{
    struct fixture *t = ctx;
    if (!t->owned || t->bus->state != SD_PROBE_BUSY) t->violation = 1;
    ++t->accesses;
    write_reg(&t->f, off, value);
}

static void check_nested(struct fixture *t)
{
    unsigned before = t->accesses;
    if (t->bus->state != SD_PROBE_BUSY || t->acquired != 1 || t->restored > 1) {
        t->violation = 1;
        return;
    }
    struct sd_probe_report r = sd_probe_sector(t->bus, 2, 1, t->ref, 40, 8);
    if (r.result != SD_PROBE_DENIED || r.recovery != SD_OWNERSHIP_UNKNOWN ||
        t->accesses != before || t->bus->state != SD_PROBE_BUSY) t->violation = 1;
    ++t->nested;
}

static int acquire(void *ctx)
{
    struct fixture *t = ctx;
    ++t->acquired;
    check_nested(t);
    t->owned = !t->grant;
    return t->grant;
}

static int restore(void *ctx)
{
    struct fixture *t = ctx;
    ++t->restored;
    if (!t->owned || !t->accesses) t->violation = 1;
    t->owned = 0;
    check_nested(t);
    return t->fail_restore;
}

static int probe_tests(const uint8_t *image)
{
    uint8_t ref[512];
    for (unsigned i = 0; i < 512; ++i) ref[i] = image[512+i];
    CHECK(!sd_probe_passed(0));
    for (int result = SD_PROBE_INVALID; result <= SD_PROBE_MATCH; ++result) {
        for (int recovery = SD_NOT_ACQUIRED; recovery <= SD_OWNERSHIP_UNKNOWN; ++recovery) {
            struct sd_probe_report report = {0};
            report.result = (enum sd_probe_result)result;
            report.recovery = (enum sd_restore_result)recovery;
            CHECK(sd_probe_passed(&report) == (result == SD_PROBE_MATCH && recovery == SD_RESTORED));
        }
    }
    enum { DENIED = DROP_CMD+1, UNCERTAIN, RESTORE_ERROR, DOUBLE_ERROR, FAST, RETRY, CORRUPT };
    for (unsigned mode = NONE; mode <= CORRUPT; ++mode) {
        struct fixture t = {0};
        struct sd_probe_bus bus = {SD_PROBE_IDLE, {&t, probe_read, probe_write}, acquire, restore};
        t.bus = &bus;
        t.ref = ref;
        t.f.ready_first = mode == FAST;
        model_sdhost_init(&t.f.host, image, 2);
        model_sdhost_set_budget(&t.f.host, 100);
        t.f.fault = mode <= DROP_CMD ? mode : NONE;
        if (mode == STALE) t.f.status = 1;
        if (mode == DENIED) t.grant = 1;
        if (mode == UNCERTAIN) t.grant = -1;
        if (mode == RESTORE_ERROR || mode == DOUBLE_ERROR) t.fail_restore = 1;
        if (mode == DOUBLE_ERROR) t.f.fault = LATE_CRC;
        if (mode == CORRUPT) { ref[0] ^= 1; ref[511] ^= 1; }
        CHECK(sd_probe_sector(&bus, 2, 2, ref, 40, 8).result == SD_PROBE_INVALID);
        CHECK(sd_probe_sector(&bus, 2, 1, ref, 40, 3).result == SD_PROBE_INVALID);
        for (unsigned b = 0; b < 17; ++b)
            CHECK(sd_probe_sector(&bus, 2, 1, ref, b, 4).result == SD_PROBE_INVALID);
        CHECK(sd_probe_sector(&bus, 2, 1, ref, 17, 3).result == SD_PROBE_INVALID);
        CHECK(!t.acquired && !t.restored && !t.accesses);
        int minimum = mode == FAST || mode == RETRY;
        struct sd_probe_report r = sd_probe_sector(&bus, 2, 1, ref, minimum ? 17 : 40, minimum ? 4 : 8);
        CHECK(t.acquired == 1 && t.restored == !t.grant);
        CHECK(!t.violation && !t.owned && t.nested == 1u + !t.grant);
        CHECK(sd_probe_passed(&r) == (mode == NONE || mode == FAST));
        if (mode == FAST) CHECK(t.f.attempts == 1 && t.f.polls == 17 + 4);
        if (t.grant) {
            CHECK(r.result == SD_PROBE_DENIED);
            CHECK(r.recovery == (t.grant < 0 ? SD_OWNERSHIP_UNKNOWN : SD_NOT_ACQUIRED));
            CHECK(!t.accesses);
        } else {
            CHECK(r.recovery == (t.fail_restore ? SD_RESTORE_FAILED : SD_RESTORED));
            if (mode == RETRY) {
                CHECK(r.result == SD_PROBE_OPEN_FAILED && r.transport == SD_TIMEOUT);
                CHECK(t.f.polls == 17 && !t.f.block);
            } else if (mode == CORRUPT) {
                CHECK(r.result == SD_PROBE_MISMATCH && r.first_diff == 0 && r.differences == 2);
            } else if (t.f.fault == NONE) {
                CHECK(r.result == SD_PROBE_MATCH && r.transport == SD_OK && r.first_diff == 512);
            } else {
                CHECK(r.result == (t.f.block ? SD_PROBE_READ_FAILED : SD_PROBE_OPEN_FAILED));
                CHECK(r.transport != SD_OK && !r.differences && r.first_diff == 512);
            }
        }
        if (t.fail_restore || t.grant < 0) {
            unsigned before = t.accesses;
            CHECK(bus.state == SD_PROBE_LOCKED);
            CHECK(sd_probe_sector(&bus, 2, 1, ref, 40, 8).result == SD_PROBE_DENIED);
            CHECK(t.acquired == 1 && t.restored == !t.grant && t.accesses == before);
        } else CHECK(bus.state == SD_PROBE_IDLE);
    }
    return 0;
}

static int evidence_tests(const uint8_t *image)
{
    uint8_t ref[512];
    for (unsigned i = 0; i < 512; ++i) ref[i] = image[512+i];

    /* Success: the raw data, independent reference and ordered command trace
       all survive intact.  With ready_first, one ACMD41 attempt is enough. */
    struct fixture t = {0};
    struct sd_probe_bus bus = {SD_PROBE_IDLE, {&t, probe_read, probe_write}, acquire, restore};
    t.bus = &bus;
    t.ref = ref;
    t.f.ready_first = 1;
    model_sdhost_init(&t.f.host, image, 2);
    model_sdhost_set_budget(&t.f.host, 100);
    struct sd_probe_evidence ev;
    for (unsigned i = 0; i < sizeof ev; ++i) ((uint8_t *)&ev)[i] = 0xa5;
    struct sd_probe_report r = sd_probe_sector_evidence(&bus, 2, 1, ref, 40, 8, &ev);
    CHECK(sd_probe_passed(&r) && sd_probe_passed(&ev.report));
    CHECK(r.result == SD_PROBE_MATCH && r.recovery == SD_RESTORED &&
          r.transport == SD_OK && r.first_diff == 512 && r.differences == 0);
    for (unsigned i = 0; i < 512; ++i) {
        CHECK(ev.sector[i] == image[512+i]);
        CHECK(ev.reference[i] == ref[i]);
    }
    CHECK(ev.event_count == 33 && ev.events_dropped == 0);
    CHECK(ev.events[0].kind == SD_TRACE_OPEN_BEGIN &&
          ev.events[0].arg == 2 && ev.events[0].status == 40);
    static const uint32_t expected[] = {0, 8, 55, 41, 2, 3, 7, 13, 17};
    unsigned commands = 0;
    for (uint32_t i = 0; i < ev.event_count; ++i) {
        if (ev.events[i].kind == SD_TRACE_COMMAND) {
            CHECK(commands < sizeof expected / sizeof expected[0]);
            CHECK(ev.events[i].cmd == expected[commands++]);
        } else if (ev.events[i].kind == SD_TRACE_WAIT) {
            CHECK(ev.events[i].outcome == SD_OK);
        }
    }
    CHECK(commands == sizeof expected / sizeof expected[0]);
    CHECK(ev.events[ev.event_count-1].kind == SD_TRACE_WAIT &&
          ev.events[ev.event_count-1].flags == 2 &&
          ev.events[ev.event_count-1].outcome == SD_OK);
    CHECK(t.f.fault == NONE && t.f.pos == 512 && !t.violation);

    /* A rejected argument is still an initialized evidence object, but it
       acquires nothing, touches no controller, and emits no trace. */
    for (unsigned i = 0; i < sizeof ev; ++i) ((uint8_t *)&ev)[i] = 0x5a;
    r = sd_probe_sector_evidence(&bus, 2, 2, ref, 40, 8, &ev);
    CHECK(r.result == SD_PROBE_INVALID && r.first_diff == 512);
    CHECK(ev.event_count == 0 && ev.events_dropped == 0);
    for (unsigned i = 0; i < 512; ++i) {
        CHECK(ev.sector[i] == 0);
        CHECK(ev.reference[i] == ref[i]);
    }
    CHECK(sd_probe_sector_evidence(&bus, 2, 1, ref, 40, 8, 0).result == SD_PROBE_INVALID);

    /* Evidence must not alias the bus or reference block: initializing it would
       destroy the very objects needed to validate the call.  Reject without
       writing either the evidence or the bus. */
    struct sd_probe_bus before_bus = bus;
    for (unsigned i = 0; i < sizeof ev; ++i) ((uint8_t *)&ev)[i] = 0x3c;
    r = sd_probe_sector_evidence(&bus, 2, 1, ev.reference, 40, 8, &ev);
    CHECK(r.result == SD_PROBE_INVALID);
    for (unsigned i = 0; i < sizeof ev; ++i) CHECK(((uint8_t *)&ev)[i] == 0x3c);
    r = sd_probe_sector_evidence(&bus, 2, 1, ref, 40, 8,
                                 (struct sd_probe_evidence *)&bus);
    CHECK(r.result == SD_PROBE_INVALID);
    CHECK(before_bus.state == bus.state && before_bus.io.ctx == bus.io.ctx &&
          before_bus.io.read == bus.io.read && before_bus.io.write == bus.io.write &&
          before_bus.acquire == bus.acquire && before_bus.restore == bus.restore);

    /* The final transfer check fails after all 512 FIFO bytes arrived.  They
       are retained for diagnosis, but no comparison or pass is allowed. */
    t = (struct fixture){0};
    bus = (struct sd_probe_bus){SD_PROBE_IDLE, {&t, probe_read, probe_write}, acquire, restore};
    t.bus = &bus;
    t.ref = ref;
    t.f.ready_first = 1;
    t.f.fault = LATE_CRC;
    model_sdhost_init(&t.f.host, image, 2);
    model_sdhost_set_budget(&t.f.host, 100);
    r = sd_probe_sector_evidence(&bus, 2, 1, ref, 40, 8, &ev);
    CHECK(r.result == SD_PROBE_READ_FAILED && r.transport == SD_CRC &&
          r.recovery == SD_RESTORED && !sd_probe_passed(&r));
    for (unsigned i = 0; i < 512; ++i) CHECK(ev.sector[i] == image[512+i]);
    CHECK(ev.event_count && ev.events[ev.event_count-1].kind == SD_TRACE_WAIT &&
          ev.events[ev.event_count-1].flags == 2 &&
          ev.events[ev.event_count-1].outcome == SD_CRC);

    /* A successful read does not erase a failed restoration or turn the run
       into a pass.  The returned evidence still carries the matching bytes. */
    t = (struct fixture){0};
    bus = (struct sd_probe_bus){SD_PROBE_IDLE, {&t, probe_read, probe_write}, acquire, restore};
    t.bus = &bus;
    t.ref = ref;
    t.f.ready_first = 1;
    t.fail_restore = 1;
    model_sdhost_init(&t.f.host, image, 2);
    model_sdhost_set_budget(&t.f.host, 100);
    r = sd_probe_sector_evidence(&bus, 2, 1, ref, 40, 8, &ev);
    CHECK(r.result == SD_PROBE_MATCH && r.recovery == SD_RESTORE_FAILED &&
          r.transport == SD_OK && !sd_probe_passed(&r));
    CHECK(bus.state == SD_PROBE_LOCKED && ev.event_count > 0);
    for (unsigned i = 0; i < 512; ++i) CHECK(ev.sector[i] == ref[i]);

    /* A mismatch between raw data and the independent reference is retained
       with its offset; the evidence reference copy follows the supplied ref. */
    t = (struct fixture){0};
    bus = (struct sd_probe_bus){SD_PROBE_IDLE, {&t, probe_read, probe_write}, acquire, restore};
    t.bus = &bus;
    t.ref = ref;
    t.f.ready_first = 1;
    model_sdhost_init(&t.f.host, image, 2);
    model_sdhost_set_budget(&t.f.host, 100);
    ref[0] ^= 1;
    r = sd_probe_sector_evidence(&bus, 2, 1, ref, 40, 8, &ev);
    CHECK(r.result == SD_PROBE_MISMATCH && r.recovery == SD_RESTORED &&
          r.first_diff == 0 && r.differences == 1 && !sd_probe_passed(&r));
    CHECK(ev.sector[0] == image[512] && ev.reference[0] == ref[0]);
    CHECK(ev.sector[1] == image[513] && ev.reference[1] == ref[1]);

    /* A small caller-owned trace ring drops only observation records.  The
       protocol still succeeds and the overflow is reported. */
    t = (struct fixture){0};
    bus = (struct sd_probe_bus){SD_PROBE_IDLE, {&t, probe_read, probe_write}, acquire, restore};
    t.bus = &bus;
    t.ref = ref;
    t.f.ready_first = 1;
    model_sdhost_init(&t.f.host, image, 2);
    model_sdhost_set_budget(&t.f.host, 100);
    struct sd_card small;
    struct sd_trace_event one;
    struct sd_trace_log log = {&one, 1, 0, 0};
    CHECK(sd_open_hc_traced(&small, &bus.io, 2, 40, &log) == SD_OK);
    CHECK(log.count == 1 && log.dropped > 0 && one.kind == SD_TRACE_OPEN_BEGIN);
    return 0;
}

int main(void)
{
    struct fake f = {0};
    struct sd_card card;
    const struct sd_io io = {&f, read_reg, write_reg};
    uint8_t image[1024], dst[512];
    for (unsigned i = 0; i < sizeof image; ++i) image[i] = i*37 + (i >> 9);
    for (unsigned mode = NONE; mode <= DROP_CMD; ++mode) {
        model_sdhost_init(&f.host, image, 2);
        model_sdhost_set_budget(&f.host, 100);
        f.fault = mode;
        f.status = mode == STALE ? 1 : 0;
        f.polls = f.writes = f.attempts = f.pos = f.arg = f.block = 0;
        int rc = sd_open_hc(&card, &io, 2, 40);
        if (mode == STALE) { CHECK(rc == SD_HOST && !f.writes); continue; }
        if (mode == NO_READY || mode == BUSY || mode == DROP_CMD) {
            CHECK(rc == SD_TIMEOUT && f.polls == 40 && !card.rca);
            if (mode == BUSY) CHECK(!f.writes);
            continue;
        }
        if (mode == BAD_ECHO || mode == SDSC || mode == NOT_TRAN) {
            CHECK(rc == SD_CARD && !card.rca);
            continue;
        }
        CHECK(rc == SD_OK && f.attempts == 2 && card.rca == 0xabcd0000);
        unsigned before = f.writes;
        CHECK(sd_read_sector(&card, 2, dst, 8) == SD_RANGE);
        CHECK(sd_read_sector(&card, 0, 0, 8) == SD_INVALID && f.writes == before);
        f.polls = 0;
        rc = sd_read_sector(&card, 1, dst, 8);
        if (mode == NONE) {
            CHECK(rc == SD_OK && f.pos == 512 && f.status == 0);
            for (unsigned i = 0; i < 512; ++i) CHECK(dst[i] == image[i+512]);
            CHECK(sd_read_sector(&card, 0, dst, 4) == SD_OK);
            for (unsigned i = 0; i < 512; ++i) CHECK(dst[i] == image[i]);
            before = f.writes;
            CHECK(sd_read_sector(&card, 0, dst, 3) == SD_TIMEOUT && f.writes == before);
        } else {
            CHECK(!card.rca);
            if (mode == CRC || mode == LATE_CRC) CHECK(rc == SD_CRC);
            else if (mode == CARD_ERROR || mode == REMOVED) CHECK(rc == SD_CARD);
            else CHECK(rc == SD_TIMEOUT && f.polls == 8);
            CHECK(f.pos == ((mode == NO_DONE || mode == LATE_CRC) ? 512u : 0u));
        }
    }
    int rc = probe_tests(image);
    return rc ? rc : evidence_tests(image);
}
