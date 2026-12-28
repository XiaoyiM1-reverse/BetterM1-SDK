#include "core/m1_lc2_journal.h"
#include "core/m1_cpu.h"

#include <stddef.h>

#if defined(__STDC_VERSION__) && __STDC_VERSION__ >= 201112L
_Static_assert(sizeof(struct m1_lc2_journal_record) ==
               M1_LC2_JOURNAL_WORDS * sizeof(uint32_t), "journal record layout");
_Static_assert(sizeof(struct m1_lc2_journal) == M1_LC2_JOURNAL_BYTES,
               "journal layout");
#endif

static void barrier(void)
{
#if defined(__GNUC__)
    __asm__ volatile ("" ::: "memory");
#endif
}

static int all_zero(const volatile struct m1_lc2_journal_record *record)
{
    const volatile uint8_t *bytes = (const volatile uint8_t *)record;
    for (uint32_t i = 0; i < sizeof(*record); ++i)
        if (bytes[i])
            return 0;
    return 1;
}

/* CRC-32/ISO-HDLC over the in-memory record bytes before the checksum word. */
static uint32_t record_crc(const volatile struct m1_lc2_journal_record *record)
{
    const volatile uint8_t *bytes = (const volatile uint8_t *)record;
    uint32_t crc = 0xffffffffu;
    for (uint32_t i = 0; i < offsetof(struct m1_lc2_journal_record, checksum); ++i) {
        crc ^= bytes[i];
        for (unsigned bit = 0; bit < 8; ++bit)
            crc = (crc >> 1) ^ (0xedb88320u & (0u - (crc & 1u)));
    }
    return ~crc;
}

static uint32_t commit_word(uint32_t crc)
{
    return crc ? crc : 1u; /* zero is the not-committed marker */
}

static int record_valid(const volatile struct m1_lc2_journal_record *record)
{
    if (record->magic != M1_LC2_JOURNAL_MAGIC ||
        record->version != M1_LC2_JOURNAL_VERSION ||
        record->checksum == 0u)
        return 0;
    return record->checksum == commit_word(record_crc(record));
}

static void write_record(volatile struct m1_lc2_journal_record *record,
                         uint32_t sequence, uint32_t run_id,
                         const struct m1_lc2_journal_event *event)
{
    record->checksum = 0u; /* invalidate before changing any content */
    record->magic = M1_LC2_JOURNAL_MAGIC;
    record->version = M1_LC2_JOURNAL_VERSION;
    record->sequence = sequence;
    record->run_id = run_id;
    record->stage = event->stage;
    record->flags = event->flags;
    record->failure_stage = event->failure_stage;
    record->failure_reason = event->failure_reason;
    for (uint32_t i = 0; i < 7u; ++i)
        record->detail[i] = event->detail[i];
    barrier();
    record->checksum = commit_word(record_crc(record));
    barrier();
#if M1_CPU_HAS_ARM_ACCESS
    /* Publish the commit only after preceding writes have left the CPU write
       buffer.  The backing mapping must still be non-cacheable; this does not
       clean a data cache. */
    m1_cpu_drain_write_buffer();
#endif
}

void m1_lc2_journal_prefix(const struct m1_lc2_journal *journal,
                           struct m1_lc2_journal_prefix *prefix)
{
    const volatile struct m1_lc2_journal *volatile_journal =
        (const volatile struct m1_lc2_journal *)journal;
    uint32_t run_id = 0u;
    uint32_t count = 0u;

    for (; count < M1_LC2_JOURNAL_SLOTS; ++count) {
        const volatile struct m1_lc2_journal_record *record =
            &volatile_journal->slots[count];
        if (!record_valid(record))
            break;
        if (record->sequence != count ||
            (count != 0u && record->run_id != run_id))
            break;
        if (count == 0u)
            run_id = record->run_id;
    }

    prefix->count = count;
    prefix->run_id = count ? run_id : 0u;
    if (count == M1_LC2_JOURNAL_SLOTS)
        prefix->tail = M1_LC2_JOURNAL_TAIL_FULL;
    else if (all_zero(&volatile_journal->slots[count]))
        prefix->tail = M1_LC2_JOURNAL_TAIL_CLEAR;
    else
        prefix->tail = M1_LC2_JOURNAL_TAIL_INCOMPLETE;
}

enum m1_lc2_journal_append_result
m1_lc2_journal_start(struct m1_lc2_journal *journal, uint32_t run_id)
{
    volatile uint8_t *bytes = (volatile uint8_t *)journal;
    struct m1_lc2_journal_event armed = {0};
    volatile struct m1_lc2_journal_record *first;

    for (uint32_t i = 0; i < sizeof(*journal); ++i)
        bytes[i] = 0u;
    armed.stage = M1_LC2_STAGE_ARMED;
    armed.flags = M1_LC2_JOURNAL_FLAG_ARMED;
    first = &((volatile struct m1_lc2_journal *)journal)->slots[0];
    write_record(first, 0u, run_id, &armed);
    return M1_LC2_JOURNAL_APPEND_OK;
}

enum m1_lc2_journal_append_result
m1_lc2_journal_append(struct m1_lc2_journal *journal,
                      const struct m1_lc2_journal_event *event)
{
    struct m1_lc2_journal_prefix prefix;
    volatile struct m1_lc2_journal_record *record;

    if (event == NULL || event->stage == 0u)
        return M1_LC2_JOURNAL_APPEND_INVALID_EVENT;
    m1_lc2_journal_prefix(journal, &prefix);
    if (prefix.tail == M1_LC2_JOURNAL_TAIL_FULL)
        return M1_LC2_JOURNAL_APPEND_FULL;
    if (prefix.tail == M1_LC2_JOURNAL_TAIL_INCOMPLETE)
        return M1_LC2_JOURNAL_APPEND_TAIL_INCOMPLETE;
    if (prefix.count == 0u)
        return M1_LC2_JOURNAL_APPEND_NOT_STARTED;
    record = &((volatile struct m1_lc2_journal *)journal)->slots[prefix.count];
    write_record(record, prefix.count, prefix.run_id, event);
    return M1_LC2_JOURNAL_APPEND_OK;
}

const struct m1_lc2_journal_record *
m1_lc2_journal_record(const struct m1_lc2_journal *journal, uint32_t sequence)
{
    struct m1_lc2_journal_prefix prefix;
    m1_lc2_journal_prefix(journal, &prefix);
    if (sequence >= prefix.count)
        return NULL;
    return &journal->slots[sequence];
}
