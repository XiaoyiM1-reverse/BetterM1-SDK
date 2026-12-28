#include <stdint.h>
#include <string.h>

#include "core/m1_lc2_journal.h"

#define CHECK(x) do { if (!(x)) return __LINE__; } while (0)

static struct m1_lc2_journal journal;
static struct m1_lc2_journal saved;
static struct m1_lc2_journal partial;

static struct m1_lc2_journal_event event(uint32_t stage, uint32_t marker)
{
    struct m1_lc2_journal_event result = {0};
    result.stage = stage;
    result.flags = stage << 8;
    result.detail[0] = marker;
    result.detail[6] = marker ^ 0xa5a55a5au;
    return result;
}

int main(void)
{
    static const uint32_t stages[] = {
        M1_LC2_STAGE_PRE_SNAPSHOT,
        M1_LC2_STAGE_HANDOFF,
        M1_LC2_STAGE_INIT,
        M1_LC2_STAGE_READ,
        M1_LC2_STAGE_RESTORE,
        M1_LC2_STAGE_REPORT,
        M1_LC2_STAGE_RECOVER,
        M1_LC2_STAGE_COMPLETE
    };
    struct m1_lc2_journal_prefix prefix;
    const struct m1_lc2_journal_record *record;
    struct m1_lc2_journal_event entry = event(M1_LC2_STAGE_HANDOFF, 0x12345678u);
    struct m1_lc2_journal_event bad = {0};
    const uint32_t run_id = 0xc0decafeu;

    CHECK(sizeof(struct m1_lc2_journal_record) == 64u);
    CHECK(sizeof(struct m1_lc2_journal) == 2048u);
    CHECK(M1_LC2_JOURNAL_SLOTS == 32u);

    memset(&journal, 0, sizeof(journal));
    m1_lc2_journal_prefix(&journal, &prefix);
    CHECK(prefix.count == 0u && prefix.run_id == 0u);
    CHECK(prefix.tail == M1_LC2_JOURNAL_TAIL_CLEAR);
    CHECK(m1_lc2_journal_record(&journal, 0u) == 0);
    CHECK(m1_lc2_journal_append(&journal, &entry) ==
          M1_LC2_JOURNAL_APPEND_NOT_STARTED);
    CHECK(m1_lc2_journal_append(&journal, &bad) ==
          M1_LC2_JOURNAL_APPEND_INVALID_EVENT);

    CHECK(m1_lc2_journal_start(&journal, run_id) == M1_LC2_JOURNAL_APPEND_OK);
    m1_lc2_journal_prefix(&journal, &prefix);
    CHECK(prefix.count == 1u && prefix.run_id == run_id);
    CHECK(prefix.tail == M1_LC2_JOURNAL_TAIL_CLEAR);
    record = m1_lc2_journal_record(&journal, 0u);
    CHECK(record != 0);
    CHECK(record->magic == M1_LC2_JOURNAL_MAGIC);
    CHECK(record->version == M1_LC2_JOURNAL_VERSION);
    CHECK(record->sequence == 0u && record->run_id == run_id);
    CHECK(record->stage == M1_LC2_STAGE_ARMED);
    CHECK(record->flags == M1_LC2_JOURNAL_FLAG_ARMED);
    CHECK(record->failure_stage == 0u && record->failure_reason == 0u);
    CHECK(record->checksum == 0x93637e13u); /* fixed layout/CRC vector */
    CHECK(m1_lc2_journal_record(&journal, 1u) == 0);

    /* Every committed stage leaves a readable prefix, even if later storage
       disappears.  Replay each prefix copied alone into a zeroed journal. */
    for (uint32_t i = 0; i < sizeof(stages) / sizeof(stages[0]); ++i) {
        entry = event(stages[i], 0x100u + i);
        CHECK(m1_lc2_journal_append(&journal, &entry) ==
              M1_LC2_JOURNAL_APPEND_OK);
        m1_lc2_journal_prefix(&journal, &prefix);
        CHECK(prefix.count == i + 2u && prefix.run_id == run_id);
        CHECK(prefix.tail == M1_LC2_JOURNAL_TAIL_CLEAR);
    }
    for (uint32_t i = 0; i < sizeof(stages) / sizeof(stages[0]); ++i) {
        record = m1_lc2_journal_record(&journal, i + 1u);
        CHECK(record != 0);
        CHECK(record->sequence == i + 1u);
        CHECK(record->stage == stages[i]);
        CHECK(record->flags == stages[i] << 8);
        CHECK(record->detail[0] == 0x100u + i);
        CHECK(record->detail[1] == 0u);
        CHECK(record->detail[6] == ((0x100u + i) ^ 0xa5a55a5au));
    }

    /* A power loss during any following 32-bit record write leaves only the
       prior prefix.  A partially written nonzero slot must never be accepted
       or overwritten by append(). */
    const uint32_t committed = 9u;
    for (uint32_t cut = 0; cut <= committed; ++cut) {
        memset(&partial, 0, sizeof(partial));
        memcpy(&partial, &journal, cut * sizeof(struct m1_lc2_journal_record));
        m1_lc2_journal_prefix(&partial, &prefix);
        CHECK(prefix.count == cut);
        CHECK(prefix.run_id == (cut ? run_id : 0u));
        CHECK(prefix.tail == M1_LC2_JOURNAL_TAIL_CLEAR);
        if (cut < committed) {
            /* The bytes following the prefix belong to an interrupted append,
               not a valid record. */
            CHECK(m1_lc2_journal_record(&partial, cut) == 0);
        }
    }
    memcpy(&saved, &journal, sizeof(saved));
    entry = event(M1_LC2_STAGE_READ, 0x77u);
    CHECK(m1_lc2_journal_append(&saved, &entry) ==
          M1_LC2_JOURNAL_APPEND_OK);
    for (uint32_t cut = 1u; cut < M1_LC2_JOURNAL_WORDS; ++cut) {
        memset(&partial, 0, sizeof(partial));
        memcpy(&partial, &journal, committed * sizeof(struct m1_lc2_journal_record));
        memcpy(&partial.slots[committed], &saved.slots[committed],
               cut * sizeof(uint32_t));
        m1_lc2_journal_prefix(&partial, &prefix);
        CHECK(prefix.count == committed && prefix.run_id == run_id);
        CHECK(prefix.tail == M1_LC2_JOURNAL_TAIL_INCOMPLETE);
        memcpy(&saved, &partial, sizeof(saved));
        CHECK(m1_lc2_journal_append(&partial, &entry) ==
              M1_LC2_JOURNAL_APPEND_TAIL_INCOMPLETE);
        CHECK(memcmp(&saved, &partial, sizeof(saved)) == 0);
    }

    /* Any single corrupted byte in any earlier record terminates the prefix
       there; valid-looking records after the damaged one are ignored. */
    for (uint32_t slot = 1u; slot <= committed; ++slot) {
        memcpy(&partial, &journal, sizeof(partial));
        ((uint8_t *)&partial)[slot * sizeof(struct m1_lc2_journal_record) + 9u]
            ^= 0x04u;
        m1_lc2_journal_prefix(&partial, &prefix);
        CHECK(prefix.count == slot && prefix.run_id == run_id);
        CHECK(prefix.tail == M1_LC2_JOURNAL_TAIL_INCOMPLETE);
        CHECK(m1_lc2_journal_record(&partial, slot) == 0);
    }
    memcpy(&partial, &journal, sizeof(partial));
    partial.slots[1].checksum = 0u;
    m1_lc2_journal_prefix(&partial, &prefix);
    CHECK(prefix.count == 1u && prefix.tail == M1_LC2_JOURNAL_TAIL_INCOMPLETE);

    /* A checksum alone does not make a record part of this run: sequence and
       run identity are checked as well. */
    memcpy(&partial, &journal, sizeof(partial));
    partial.slots[2].sequence += 1u;
    m1_lc2_journal_prefix(&partial, &prefix);
    CHECK(prefix.count == 2u && prefix.tail == M1_LC2_JOURNAL_TAIL_INCOMPLETE);
    memcpy(&partial, &journal, sizeof(partial));
    partial.slots[2].run_id ^= 1u;
    m1_lc2_journal_prefix(&partial, &prefix);
    CHECK(prefix.count == 2u && prefix.tail == M1_LC2_JOURNAL_TAIL_INCOMPLETE);

    /* Fill all 32 slots.  At capacity appends must be refused without a write. */
    for (uint32_t i = committed; i < M1_LC2_JOURNAL_SLOTS; ++i) {
        entry = event(M1_LC2_STAGE_READ, i);
        CHECK(m1_lc2_journal_append(&journal, &entry) ==
              M1_LC2_JOURNAL_APPEND_OK);
    }
    m1_lc2_journal_prefix(&journal, &prefix);
    CHECK(prefix.count == M1_LC2_JOURNAL_SLOTS &&
          prefix.tail == M1_LC2_JOURNAL_TAIL_FULL);
    memcpy(&saved, &journal, sizeof(saved));
    entry = event(M1_LC2_STAGE_COMPLETE, 0xffffffffu);
    CHECK(m1_lc2_journal_append(&journal, &entry) ==
          M1_LC2_JOURNAL_APPEND_FULL);
    CHECK(memcmp(&saved, &journal, sizeof(saved)) == 0);
    CHECK(m1_lc2_journal_record(&journal, M1_LC2_JOURNAL_SLOTS - 1u) != 0);
    CHECK(m1_lc2_journal_record(&journal, M1_LC2_JOURNAL_SLOTS) == 0);

    /* Starting a collected run replaces the whole image; an old record can
       never be mistaken for the new run. */
    CHECK(m1_lc2_journal_start(&journal, run_id + 1u) == M1_LC2_JOURNAL_APPEND_OK);
    m1_lc2_journal_prefix(&journal, &prefix);
    CHECK(prefix.count == 1u && prefix.run_id == run_id + 1u);
    CHECK(prefix.tail == M1_LC2_JOURNAL_TAIL_CLEAR);
    CHECK(m1_lc2_journal_record(&journal, 1u) == 0);
    return 0;
}
