/* Reuse the host contract's static producers, without exporting a BSP ABI. */
#define main contract_tests
#include "../../test_cache_contract.c"
#undef main
#include <string.h>

enum { LINE = 32, IMAGE = 3, SLOT = IMAGE, N = IMAGE + 2 };
#define P UINT32_C(0x015da000)
#define WRITE (UINT32_C(0xc0000000) + P)
#define EXEC (P + (UINT32_C(1) << 25)) /* low VA, example FCSE PID 1 */
#define DMA (WRITE + SLOT * LINE)

typedef struct { uint32_t word[LINE / 4]; } line;
typedef struct { line data; bool resident, dirty; } entry;
enum fault { OK, NO_CLEAN, NO_DRAIN, NO_EXTERNAL, WRONG_I, NO_FETCH,
             SHORT_D, SHORT_I, NO_PRE, NO_POST };
struct model {
    entry d[N], pending[N], i[2], prefetch;
    line ram[N], instruction_bus[2];
    enum fault fault;
    bool bad, published, device, ready, read;
};

static void store(struct model *m, unsigned n, line value, bool cached)
{
    if (n >= SLOT && m->device) m->bad = true;
    entry *dst = cached ? &m->d[n] : &m->pending[n];
    *dst = (entry){ value, true, cached };
}

static line load(struct model *m, unsigned n)
{
    if (n >= SLOT && m->device) m->bad = true;
    if (!m->d[n].resident) m->d[n] = (entry){ m->ram[n], true, false };
    return m->d[n].data;
}

static void event_sink(void *ctx, enum event op, uint32_t addr)
{
    struct model *m = ctx;
    unsigned n = (addr - WRITE) / LINE;
    switch (op) {
    case CLEAN: case CLEAN_INV: case D_INV:
        if (n >= N || addr % LINE || (n >= SLOT && m->device)) {
            m->bad = true;
            return;
        }
        if ((m->fault == NO_CLEAN && op == CLEAN) ||
            (m->fault == SHORT_D && n == IMAGE - 1) ||
            (m->fault == NO_POST && op == D_INV) ||
            (m->fault == NO_PRE && op == CLEAN_INV)) return;
        if (op != D_INV && m->d[n].dirty) {
            store(m, n, m->d[n].data, false);
            m->d[n].dirty = false;
        }
        if (op != CLEAN) m->d[n] = (entry){0};
        break;
    case DRAIN:
        if (m->fault == NO_DRAIN) return;
        for (unsigned j = 0; j < N; ++j) {
            if (m->pending[j].resident) m->ram[j] = m->pending[j].data;
            m->pending[j].resident = false;
        }
        break;
    case EXTERNAL:
        if (m->fault != NO_EXTERNAL)
            memcpy(m->instruction_bus, m->ram, sizeof m->instruction_bus);
        break;
    case I_INV:
        if (m->fault == WRONG_I) addr -= EXEC - P; /* raw VA misses PID 1 */
        if (addr < EXEC || addr >= EXEC + 2 * LINE || addr % LINE) {
            if (m->fault != WRONG_I) m->bad = true;
            return;
        }
        if (m->fault != SHORT_I || addr != EXEC + LINE)
            m->i[(addr - EXEC) / LINE].resident = false;
        break;
    case FETCH:
        if (m->fault != NO_FETCH) m->prefetch.resident = false;
        break;
    case PUBLISH:
        m->published = true;
        break;
    case START:
        if (!m->published || m->device) m->bad = true;
        m->published = false;
        m->device = true;
        break;
    case ACQUIRE:
        if (!m->device || !m->ready) m->bad = true;
        m->device = m->ready = false;
        break;
    case READ:
        if (m->device || addr != DMA) m->bad = true;
        m->read = true;
        break;
    }
}

/* Two fixed A32 mov/add/bx lr fixtures, entry in last word of line zero.
 * Last line represents initialized data and the zero-filled segment tail. */
static const line programs[2][IMAGE] = {
    { {{[7] = 0xe3a00001}}, {{0xe2800002, 0xe12fff1e}}, {{0xaa, 0x55}} },
    { {{[7] = 0xe3a00004}}, {{0xe2800008, 0xe12fff1e}}, {{0xbb}} }
};

static bool publish(struct model *m, unsigned which, bool cached)
{
    struct span write = { cached ? WRITE : UINT32_C(0x40000000) + P, IMAGE * LINE };
    struct span exec = { EXEC + LINE - 4, 12 };
    if (!cached) {
        lines(event_sink, m, CLEAN_INV, (struct span){WRITE, IMAGE * LINE});
        event_sink(m, DRAIN, 0);
    }
    for (unsigned j = 0; j < IMAGE; ++j) store(m, j, programs[which][j], cached);
    return elf_publish(event_sink, m, write, exec, cached, true, true);
}

static line fetch(struct model *m, unsigned n)
{
    if (!m->i[n].resident) m->i[n] = (entry){m->instruction_bus[n], true, false};
    if (n) return m->i[n].data;
    if (!m->prefetch.resident) m->prefetch = m->i[n];
    return m->prefetch.data;
}

static int reloads(void)
{
    struct model m = {0};
    for (unsigned j = 0; j < 100; ++j) {
        unsigned id = j % 2;
        CHECK(publish(&m, id, (j % 4) != 2));
        CHECK(!memcmp(m.ram, programs[id], sizeof programs[id]));
        for (unsigned k = 0; k < 2; ++k) {
            line code = fetch(&m, k);
            CHECK(!memcmp(&code, &programs[id][k], LINE));
        }
        line data = load(&m, 2);
        CHECK(!memcmp(&data, &programs[id][2], LINE));
        CHECK(!m.bad);
    }
    return 0;
}

static int failures(void)
{
    for (int f = NO_CLEAN; f <= SHORT_I; ++f) {
        struct model m = {0};
        CHECK(publish(&m, 0, true));
        (void)fetch(&m, 0);
        (void)fetch(&m, 1);
        m.fault = (enum fault)f;
        CHECK(publish(&m, 1, true));
        unsigned first = (f == SHORT_I || f == SHORT_D) ? 1u : 0u;
        unsigned second = (f == NO_FETCH || f == SHORT_D) ? 1u : 0u;
        line mov = fetch(&m, 0), add = fetch(&m, 1);
        CHECK(mov.word[7] == programs[first][0].word[7]);
        CHECK(add.word[0] == programs[second][1].word[0]);
        CHECK(m.ram[2].word[1] == ((f == SHORT_D || f == NO_CLEAN || f == NO_DRAIN) ? 0x55u : 0u));
        CHECK(!m.bad);
    }
    for (unsigned skip = 0; skip < 2; ++skip) {
        struct model m = {0};
        store(&m, 0, programs[0][0], true);
        m.fault = skip ? NO_PRE : OK;
        CHECK(publish(&m, 1, false));
        CHECK(m.ram[0].word[7] == programs[1][0].word[7]);
        event_sink(&m, CLEAN, WRITE); /* simulate late writeback */
        event_sink(&m, DRAIN, 0);
        CHECK(m.ram[0].word[7] == programs[1 - skip][0].word[7]);
        CHECK(!m.bad);
    }
    return 0;
}

static int transfers(void)
{
    for (unsigned skip = 0; skip < 2; ++skip) {
        struct model m = {0};
        m.fault = skip ? NO_POST : OK;
        store(&m, SLOT, programs[0][0], true);
        CHECK(usb_submit(event_sink, &m, DMA, false));
        CHECK(!m.d[SLOT].resident && !m.d[SLOT + 1].resident);
        CHECK(m.ram[SLOT].word[7] == programs[0][0].word[7]);
        CHECK(!usb_release(event_sink, &m, DMA, false, false, true));
        CHECK(m.device && !m.read);
        /* Inject stale clean tags, not a permitted CPU access during DMA. */
        for (unsigned j = 0; j < 2; ++j) {
            m.d[SLOT + j] = (entry){m.ram[SLOT + j], true, false};
            m.ram[SLOT + j] = programs[1][j];
        }
        m.ready = true;
        CHECK(usb_release(event_sink, &m, DMA, false, true, true));
        CHECK(m.read && !m.device);
        line head = load(&m, SLOT), tail = load(&m, SLOT + 1);
        CHECK(head.word[7] == programs[1 - skip][0].word[7]);
        CHECK(tail.word[0] == (skip ? 0u : programs[1][1].word[0]));
        CHECK(!m.bad);
    }
    for (unsigned skip = 0; skip < 2; ++skip) {
        struct model m = {0};
        m.fault = skip ? NO_DRAIN : OK;
        store(&m, SLOT + 1, programs[0][1], true);
        CHECK(usb_submit(event_sink, &m, DMA, true));
        CHECK(m.device && m.ram[SLOT + 1].word[0] == (skip ? 0u : programs[0][1].word[0]));
        m.ready = true;
        CHECK(usb_release(event_sink, &m, DMA, true, true, false));
        CHECK(!m.device && !m.bad);
    }
    return 0;
}

int main(void)
{
    CHECK(contract_tests() == 0);
    CHECK(reloads() == 0);
    CHECK(failures() == 0);
    CHECK(transfers() == 0);
    puts("PASS: contract, 100 reloads, 7 publication faults, alias writeback, OUT/IN");
    return 0;
}
