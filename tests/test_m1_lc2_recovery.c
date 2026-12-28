#include <stdint.h>
#include <string.h>

#include "core/m1_lc2_recovery.h"

#define CHECK(x) do { if (!(x)) return __LINE__; } while (0)

static struct m1_lc2_journal journal;
static struct m1_lc2_journal saved;
static struct m1_lc2_recovery_view view;

static struct m1_lc2_journal_event make_event(uint32_t stage, uint32_t flags)
{
    struct m1_lc2_journal_event event = {0};
    event.stage = stage;
    event.flags = flags;
    return event;
}

static int append(uint32_t stage, uint32_t flags)
{
    struct m1_lc2_journal_event event = make_event(stage, flags);
    return m1_lc2_journal_append(&journal, &event) ==
           M1_LC2_JOURNAL_APPEND_OK;
}

int main(void)
{
    struct m1_lc2_journal_event event;
    const uint32_t first_run = 0x13572468u;
    const uint32_t second_run = 0x24681357u;

    CHECK(m1_lc2_recovery_inspect(NULL, &view) ==
          M1_LC2_RECOVERY_INVALID_ARGUMENT);
    CHECK(m1_lc2_recovery_inspect(&journal, NULL) ==
          M1_LC2_RECOVERY_INVALID_ARGUMENT);
    CHECK(m1_lc2_recovery_begin_run(NULL, first_run) ==
          M1_LC2_RECOVERY_BEGIN_INVALID_ARGUMENT);
    CHECK(m1_lc2_recovery_mark_collected(NULL) ==
          M1_LC2_JOURNAL_APPEND_INVALID_EVENT);

    /* A zero journal is the only empty state that permits a new run. */
    memset(&journal, 0, sizeof(journal));
    saved = journal;
    CHECK(m1_lc2_recovery_inspect(&journal, &view) == M1_LC2_RECOVERY_EMPTY);
    CHECK(memcmp(&journal, &saved, sizeof(journal)) == 0);
    CHECK(view.status == M1_LC2_RECOVERY_EMPTY);
    CHECK(view.valid_records == 0u && view.tail == M1_LC2_JOURNAL_TAIL_CLEAR);
    CHECK(view.run_id == 0u && view.last_stage == 0u);
    CHECK(view.first_failure_stage == 0u);
    CHECK(view.first_failure_reason == 0u);
    CHECK(view.last_record.checksum == 0u);
    CHECK(m1_lc2_recovery_can_start(&view) == 1);
    CHECK(m1_lc2_recovery_can_start(NULL) == 0);

    /* A partial first slot is not an empty log and must never be cleared. */
    CHECK(m1_lc2_recovery_begin_run(&journal, first_run) ==
          M1_LC2_RECOVERY_BEGIN_OK);
    CHECK(m1_lc2_recovery_inspect(&journal, &view) ==
          M1_LC2_RECOVERY_UNFINISHED);
    CHECK(view.valid_records == 1u && view.run_id == first_run);
    CHECK(view.last_stage == M1_LC2_STAGE_ARMED);
    CHECK(view.last_flags == M1_LC2_JOURNAL_FLAG_ARMED);
    CHECK(view.last_record.sequence == 0u);
    CHECK(m1_lc2_recovery_can_start(&view) == 0);
    CHECK(m1_lc2_recovery_mark_collected(&journal) ==
          M1_LC2_JOURNAL_APPEND_INVALID_EVENT);
    saved = journal;
    CHECK(m1_lc2_recovery_begin_run(&journal, second_run) ==
          M1_LC2_RECOVERY_BEGIN_PRIOR_STATE);
    CHECK(memcmp(&journal, &saved, sizeof(journal)) == 0);

    memset(&journal, 0, sizeof(journal));
    CHECK(m1_lc2_recovery_begin_run(&journal, first_run) ==
          M1_LC2_RECOVERY_BEGIN_OK);
    journal.slots[0].checksum = 0u;
    saved = journal;
    CHECK(m1_lc2_recovery_inspect(&journal, &view) ==
          M1_LC2_RECOVERY_INCONSISTENT);
    CHECK(view.valid_records == 0u);
    CHECK(view.tail == M1_LC2_JOURNAL_TAIL_INCOMPLETE);
    CHECK(view.run_id == 0u && view.last_stage == 0u);
    CHECK(m1_lc2_recovery_can_start(&view) == 0);
    CHECK(m1_lc2_recovery_begin_run(&journal, second_run) ==
          M1_LC2_RECOVERY_BEGIN_PRIOR_STATE);
    CHECK(memcmp(&journal, &saved, sizeof(journal)) == 0);

    /* Ordinary unfinished work, plus first-failure aggregation. */
    memset(&journal, 0, sizeof(journal));
    CHECK(m1_lc2_recovery_begin_run(&journal, first_run) ==
          M1_LC2_RECOVERY_BEGIN_OK);
    CHECK(append(M1_LC2_STAGE_PRE_SNAPSHOT, M1_LC2_JOURNAL_FLAG_RESTORE_PROVEN));
    CHECK(append(M1_LC2_STAGE_HANDOFF, 0u));
    event = make_event(M1_LC2_STAGE_READ, 0u);
    event.failure_stage = M1_LC2_STAGE_READ;
    event.failure_reason = 0x12345678u;
    for (uint32_t i = 0; i < 7u; ++i)
        event.detail[i] = 0xa0000000u + i;
    CHECK(m1_lc2_journal_append(&journal, &event) ==
          M1_LC2_JOURNAL_APPEND_OK);
    event = make_event(M1_LC2_STAGE_REPORT, 0u);
    event.failure_stage = M1_LC2_STAGE_RESTORE;
    event.failure_reason = 0x87654321u;
    CHECK(m1_lc2_journal_append(&journal, &event) ==
          M1_LC2_JOURNAL_APPEND_OK);
    CHECK(append(M1_LC2_STAGE_COMPLETE, M1_LC2_JOURNAL_FLAG_FINISHED));

    saved = journal;
    CHECK(m1_lc2_recovery_inspect(&journal, &view) ==
          M1_LC2_RECOVERY_NEEDS_COLLECTION);
    CHECK(memcmp(&journal, &saved, sizeof(journal)) == 0);
    CHECK(view.valid_records == 6u &&
          view.tail == M1_LC2_JOURNAL_TAIL_CLEAR);
    CHECK(view.run_id == first_run && view.last_stage == M1_LC2_STAGE_COMPLETE);
    CHECK(view.last_flags == M1_LC2_JOURNAL_FLAG_FINISHED);
    CHECK(view.last_record.sequence == 5u);
    CHECK(view.first_failure_stage == M1_LC2_STAGE_READ);
    CHECK(view.first_failure_reason == 0x12345678u);
    for (uint32_t i = 0; i < 7u; ++i)
        CHECK(view.first_failure_detail[i] == 0xa0000000u + i);
    CHECK(m1_lc2_recovery_can_start(&view) == 0);
    saved = journal;
    CHECK(m1_lc2_recovery_begin_run(&journal, second_run) ==
          M1_LC2_RECOVERY_BEGIN_PRIOR_STATE);
    CHECK(memcmp(&journal, &saved, sizeof(journal)) == 0);
    CHECK(m1_lc2_recovery_mark_collected(&journal) ==
          M1_LC2_JOURNAL_APPEND_OK);
    CHECK(m1_lc2_recovery_inspect(&journal, &view) ==
          M1_LC2_RECOVERY_COLLECTED);
    CHECK(view.valid_records == 7u);
    CHECK(view.run_id == first_run);
    CHECK(view.last_flags == (M1_LC2_JOURNAL_FLAG_FINISHED |
                              M1_LC2_JOURNAL_FLAG_COLLECTED));
    CHECK(view.first_failure_stage == M1_LC2_STAGE_READ);
    CHECK(view.first_failure_reason == 0x12345678u);
    CHECK(view.first_failure_detail[6] == 0xa0000006u);
    CHECK(m1_lc2_recovery_can_start(&view) == 1);
    CHECK(m1_lc2_recovery_mark_collected(&journal) ==
          M1_LC2_JOURNAL_APPEND_INVALID_EVENT);

    /* Only after collection does the gated start replace the old evidence. */
    CHECK(m1_lc2_recovery_begin_run(&journal, second_run) ==
          M1_LC2_RECOVERY_BEGIN_OK);
    CHECK(m1_lc2_recovery_inspect(&journal, &view) ==
          M1_LC2_RECOVERY_UNFINISHED);
    CHECK(view.valid_records == 1u && view.run_id == second_run);
    CHECK(view.first_failure_stage == 0u);
    CHECK(view.first_failure_reason == 0u);
    CHECK(view.last_record.sequence == 0u);

    /* Unknown ownership is evidence and remains blocking even with a later
       FINISHED record. */
    memset(&journal, 0, sizeof(journal));
    CHECK(m1_lc2_recovery_begin_run(&journal, first_run) ==
          M1_LC2_RECOVERY_BEGIN_OK);
    CHECK(append(M1_LC2_STAGE_HANDOFF,
                 M1_LC2_JOURNAL_FLAG_OWNERSHIP_UNKNOWN));
    saved = journal;
    CHECK(m1_lc2_recovery_inspect(&journal, &view) ==
          M1_LC2_RECOVERY_OWNERSHIP_UNKNOWN);
    CHECK(view.valid_records == 2u && view.last_stage == M1_LC2_STAGE_HANDOFF);
    CHECK(view.last_flags == M1_LC2_JOURNAL_FLAG_OWNERSHIP_UNKNOWN);
    CHECK(m1_lc2_recovery_can_start(&view) == 0);
    CHECK(m1_lc2_recovery_begin_run(&journal, second_run) ==
          M1_LC2_RECOVERY_BEGIN_PRIOR_STATE);
    CHECK(memcmp(&journal, &saved, sizeof(journal)) == 0);
    CHECK(m1_lc2_recovery_mark_collected(&journal) ==
          M1_LC2_JOURNAL_APPEND_INVALID_EVENT);
    CHECK(append(M1_LC2_STAGE_COMPLETE, M1_LC2_JOURNAL_FLAG_FINISHED));
    CHECK(m1_lc2_recovery_inspect(&journal, &view) ==
          M1_LC2_RECOVERY_OWNERSHIP_UNKNOWN);
    CHECK(view.last_flags == M1_LC2_JOURNAL_FLAG_FINISHED);
    CHECK(m1_lc2_recovery_can_start(&view) == 0);

    /* Semantic damage is preserved, not repaired or treated as collectable. */
    memset(&journal, 0, sizeof(journal));
    CHECK(m1_lc2_recovery_begin_run(&journal, first_run) ==
          M1_LC2_RECOVERY_BEGIN_OK);
    CHECK(append(M1_LC2_STAGE_COMPLETE, M1_LC2_JOURNAL_FLAG_COLLECTED));
    CHECK(m1_lc2_recovery_inspect(&journal, &view) ==
          M1_LC2_RECOVERY_INCONSISTENT);
    CHECK(m1_lc2_recovery_can_start(&view) == 0);
    CHECK(m1_lc2_recovery_mark_collected(&journal) ==
          M1_LC2_JOURNAL_APPEND_INVALID_EVENT);

    memset(&journal, 0, sizeof(journal));
    CHECK(m1_lc2_recovery_begin_run(&journal, first_run) ==
          M1_LC2_RECOVERY_BEGIN_OK);
    CHECK(append(M1_LC2_STAGE_COMPLETE, M1_LC2_JOURNAL_FLAG_FINISHED));
    CHECK(append(M1_LC2_STAGE_REPORT, 0u));
    CHECK(m1_lc2_recovery_inspect(&journal, &view) ==
          M1_LC2_RECOVERY_INCONSISTENT);
    CHECK(view.valid_records == 3u);
    CHECK(m1_lc2_recovery_can_start(&view) == 0);

    memset(&journal, 0, sizeof(journal));
    CHECK(m1_lc2_recovery_begin_run(&journal, first_run) ==
          M1_LC2_RECOVERY_BEGIN_OK);
    CHECK(append(M1_LC2_STAGE_COMPLETE, M1_LC2_JOURNAL_FLAG_FINISHED));
    CHECK(append(M1_LC2_STAGE_COMPLETE, M1_LC2_JOURNAL_FLAG_FINISHED));
    CHECK(m1_lc2_recovery_inspect(&journal, &view) ==
          M1_LC2_RECOVERY_INCONSISTENT);
    CHECK(m1_lc2_recovery_can_start(&view) == 0);

    memset(&journal, 0, sizeof(journal));
    CHECK(m1_lc2_recovery_begin_run(&journal, first_run) ==
          M1_LC2_RECOVERY_BEGIN_OK);
    CHECK(append(M1_LC2_STAGE_COMPLETE, M1_LC2_JOURNAL_FLAG_FINISHED));
    CHECK(append(M1_LC2_STAGE_COMPLETE, M1_LC2_JOURNAL_FLAG_FINISHED |
                                        M1_LC2_JOURNAL_FLAG_COLLECTED));
    CHECK(append(M1_LC2_STAGE_REPORT, 0u));
    CHECK(m1_lc2_recovery_inspect(&journal, &view) ==
          M1_LC2_RECOVERY_INCONSISTENT);
    CHECK(m1_lc2_recovery_can_start(&view) == 0);

    /* A writer may mark FINISHED and COLLECTED together on its final record. */
    memset(&journal, 0, sizeof(journal));
    CHECK(m1_lc2_recovery_begin_run(&journal, first_run) ==
          M1_LC2_RECOVERY_BEGIN_OK);
    CHECK(append(M1_LC2_STAGE_COMPLETE, M1_LC2_JOURNAL_FLAG_FINISHED |
                                        M1_LC2_JOURNAL_FLAG_COLLECTED));
    CHECK(m1_lc2_recovery_inspect(&journal, &view) ==
          M1_LC2_RECOVERY_COLLECTED);
    CHECK(view.valid_records == 2u);
    CHECK(m1_lc2_recovery_can_start(&view) == 1);

    /* A full unfinished log must not be collected. */
    memset(&journal, 0, sizeof(journal));
    CHECK(m1_lc2_recovery_begin_run(&journal, first_run) ==
          M1_LC2_RECOVERY_BEGIN_OK);
    for (uint32_t i = 1u; i < M1_LC2_JOURNAL_SLOTS; ++i)
        CHECK(append(M1_LC2_STAGE_READ, 0u));
    CHECK(m1_lc2_recovery_inspect(&journal, &view) ==
          M1_LC2_RECOVERY_UNFINISHED);
    CHECK(view.valid_records == M1_LC2_JOURNAL_SLOTS);
    CHECK(view.tail == M1_LC2_JOURNAL_TAIL_FULL);
    CHECK(m1_lc2_recovery_can_start(&view) == 0);
    saved = journal;
    CHECK(m1_lc2_recovery_mark_collected(&journal) ==
          M1_LC2_JOURNAL_APPEND_INVALID_EVENT);
    CHECK(memcmp(&journal, &saved, sizeof(journal)) == 0);

    /* A partial record after FINISHED hides none of the readable prefix. */
    memset(&journal, 0, sizeof(journal));
    CHECK(m1_lc2_recovery_begin_run(&journal, first_run) ==
          M1_LC2_RECOVERY_BEGIN_OK);
    CHECK(append(M1_LC2_STAGE_COMPLETE, M1_LC2_JOURNAL_FLAG_FINISHED));
    journal.slots[2].magic = M1_LC2_JOURNAL_MAGIC;
    saved = journal;
    CHECK(m1_lc2_recovery_inspect(&journal, &view) ==
          M1_LC2_RECOVERY_NEEDS_COLLECTION);
    CHECK(memcmp(&journal, &saved, sizeof(journal)) == 0);
    CHECK(view.valid_records == 2u);
    CHECK(view.tail == M1_LC2_JOURNAL_TAIL_INCOMPLETE);
    CHECK(m1_lc2_recovery_can_start(&view) == 0);
    CHECK(m1_lc2_recovery_mark_collected(&journal) ==
          M1_LC2_JOURNAL_APPEND_TAIL_INCOMPLETE);
    CHECK(memcmp(&journal, &saved, sizeof(journal)) == 0);

    return 0;
}
