/* Host-only executable spec: all operations are injected trace events. */
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>

enum event { CLEAN, CLEAN_INV, D_INV, DRAIN, EXTERNAL, I_INV, FETCH,
             PUBLISH, START, ACQUIRE, READ };
struct call { enum event op; uint32_t addr; };
struct span { uint32_t base, size; };
typedef void (*record_fn)(void *, enum event, uint32_t);

static bool valid(struct span s)
{
    return (uint64_t)s.base + s.size <= (UINT64_C(1) << 32);
}

/* Address operands are already MVAs; caller verified complete-line ownership. */
static void lines(record_fn emit, void *ctx, enum event op, struct span s)
{
    if (!s.size) return;
    const uint32_t mask = UINT32_C(0xffffffe0);
    uint32_t last = (uint32_t)((uint64_t)s.base + s.size - 1u) & mask;
    for (uint32_t line = s.base & mask;; line += 32u) {
        emit(ctx, op, line);
        if (line == last) break;
    }
}

/* E3–E7 only; setup and actual transfer of control are outside this test. */
static bool elf_publish(record_fn emit, void *ctx, struct span write,
                        struct span exec, bool cache_write, bool cache_exec,
                        bool external)
{
    if (!valid(write) || !valid(exec)) return false;
    if (!write.size && !exec.size) return true;
    if (cache_write) lines(emit, ctx, CLEAN, write);
    emit(ctx, DRAIN, 0);
    if (external) emit(ctx, EXTERNAL, 0);
    if (cache_exec) lines(emit, ctx, I_INV, exec);
    emit(ctx, FETCH, 0);
    return true;
}

/* Full isolated, cacheable 64-byte USB bounce slot, regardless of packet size. */
static bool usb_submit(record_fn emit, void *ctx, uint32_t mva, bool in)
{
    struct span slot = { mva, 64 };
    if ((mva & 31u) || !valid(slot)) return false;
    lines(emit, ctx, in ? CLEAN : CLEAN_INV, slot);
    emit(ctx, DRAIN, 0);
    emit(ctx, PUBLISH, 0);
    emit(ctx, START, 0);
    return true;
}

static bool usb_release(record_fn emit, void *ctx, uint32_t mva,
                        bool in, bool stopped_visible, bool consume)
{
    struct span slot = { mva, 64 };
    if (!stopped_visible || (mva & 31u) || !valid(slot)) return false;
    emit(ctx, ACQUIRE, 0);
    if (!in) {
        lines(emit, ctx, D_INV, slot);
        if (consume) emit(ctx, READ, mva);
    }
    return true;
}

struct trace { struct call calls[16]; size_t count; bool overflow; };

static void record(void *ctx, enum event op, uint32_t addr)
{
    struct trace *t = ctx;
    if (t->count == sizeof(t->calls) / sizeof(t->calls[0])) {
        t->overflow = true;
        return;
    }
    t->calls[t->count++] = (struct call){ op, addr };
}

static bool matches(const struct trace *t, const struct call *want, size_t n)
{
    if (t->overflow || t->count != n) return false;
    for (size_t i = 0; i < n; ++i) {
        if (t->calls[i].op != want[i].op || t->calls[i].addr != want[i].addr)
            return false;
    }
    return true;
}

#define CHECK(x) do { \
    if (!(x)) { fprintf(stderr, "line %d: %s\n", __LINE__, #x); return 1; } \
} while (0)
#define MATCH(t, a) CHECK(matches(&(t), a, sizeof(a) / sizeof((a)[0])))

int main(void)
{
    struct trace t = { 0 };
    const struct span empty = { 0, 0 };
    const struct span edge = { UINT32_MAX, 1 };
    const struct span overflow = { UINT32_MAX, 2 };
    const struct span write = { UINT32_C(0xc15da01f), 2 };
    /* Separate fetch alias MVA (illustrative nonzero FCSE PID). */
    const struct span exec = { UINT32_C(0x035da01f), 2 };
    const struct call alias[] = {
        { CLEAN, UINT32_C(0xc15da000) }, { CLEAN, UINT32_C(0xc15da020) },
        { DRAIN, 0 }, { EXTERNAL, 0 }, { I_INV, UINT32_C(0x035da000) },
        { I_INV, UINT32_C(0x035da020) }, { FETCH, 0 }
    };
    CHECK(elf_publish(record, &t, write, exec, true, true, true));
    MATCH(t, alias);

    t = (struct trace){ 0 };
    CHECK(!elf_publish(record, &t, overflow, exec, true, true, true));
    CHECK(!elf_publish(record, &t, write, overflow, true, true, true));
    CHECK(elf_publish(record, &t, empty, empty, true, true, true));
    CHECK(matches(&t, NULL, 0));

    /* A noncacheable write still requires drain. */
    const struct call limit[] = {
        { DRAIN, 0 }, { I_INV, UINT32_C(0xffffffe0) }, { FETCH, 0 }
    };
    CHECK(elf_publish(record, &t, write, edge, false, true, false));
    MATCH(t, limit);

    t = (struct trace){ 0 };
    const struct call uncached[] = { { DRAIN, 0 }, { FETCH, 0 } };
    CHECK(elf_publish(record, &t, write, exec, false, false, false));
    MATCH(t, uncached);

    t = (struct trace){ 0 };
    const uint32_t slot = UINT32_C(0xc15da000);
    CHECK(!usb_submit(record, &t, slot + 1u, false));
    CHECK(!usb_submit(record, &t, UINT32_C(0xffffffe0), true));
    CHECK(!usb_release(record, &t, slot, false, false, true));
    CHECK(matches(&t, NULL, 0));

    const struct call rx[] = {
        { CLEAN_INV, slot }, { CLEAN_INV, slot + 32u }, { DRAIN, 0 },
        { PUBLISH, 0 }, { START, 0 }, { ACQUIRE, 0 }, { D_INV, slot },
        { D_INV, slot + 32u }, { READ, slot }
    };
    CHECK(usb_submit(record, &t, slot, false));
    CHECK(usb_release(record, &t, slot, false, true, true));
    MATCH(t, rx);

    t = (struct trace){ 0 };
    CHECK(usb_submit(record, &t, slot, false));
    CHECK(usb_release(record, &t, slot, false, true, false));
    CHECK(matches(&t, rx, sizeof(rx) / sizeof(rx[0]) - 1u));

    t = (struct trace){ 0 };
    const struct call tx[] = {
        { CLEAN, slot }, { CLEAN, slot + 32u }, { DRAIN, 0 },
        { PUBLISH, 0 }, { START, 0 }, { ACQUIRE, 0 }
    };
    CHECK(usb_submit(record, &t, slot, true));
    CHECK(usb_release(record, &t, slot, true, true, false));
    MATCH(t, tx);
    return 0;
}
