#include "core/m1_lc2_recovery.h"

#include <stddef.h>
#include <string.h>

static void copy_record(const volatile struct m1_lc2_journal_record *source,
                        struct m1_lc2_journal_record *target)
{
    const volatile uint32_t *from = (const volatile uint32_t *)source;
    uint32_t *to = (uint32_t *)target;
    uint32_t i;

    for (i = 0; i < M1_LC2_JOURNAL_WORDS; ++i)
        to[i] = from[i];
}

enum m1_lc2_recovery_status m1_lc2_recovery_inspect(
    const struct m1_lc2_journal *journal,
    struct m1_lc2_recovery_view *view)
{
    const volatile struct m1_lc2_journal *volatile_journal;
    struct m1_lc2_journal_prefix prefix;
    uint32_t finished_records = 0u;
    uint32_t collected_records = 0u;
    uint32_t saw_unknown = 0u;
    uint32_t first_finished = 0u;
    uint32_t i;

    if (view == NULL)
        return M1_LC2_RECOVERY_INVALID_ARGUMENT;
    memset(view, 0, sizeof(*view));
    if (journal == NULL)
        return view->status = M1_LC2_RECOVERY_INVALID_ARGUMENT;

    m1_lc2_journal_prefix(journal, &prefix);
    view->valid_records = prefix.count;
    view->tail = prefix.tail;
    view->run_id = prefix.run_id;
    volatile_journal = (const volatile struct m1_lc2_journal *)journal;

    for (i = 0; i < prefix.count; ++i) {
        const uint32_t flags = volatile_journal->slots[i].flags;
        const uint32_t failed = volatile_journal->slots[i].failure_stage |
                                volatile_journal->slots[i].failure_reason;

        if ((flags & M1_LC2_JOURNAL_FLAG_FINISHED) != 0u) {
            if (finished_records == 0u)
                first_finished = i;
            ++finished_records;
        }
        if ((flags & M1_LC2_JOURNAL_FLAG_COLLECTED) != 0u)
            ++collected_records;
        if ((flags & M1_LC2_JOURNAL_FLAG_OWNERSHIP_UNKNOWN) != 0u)
            saw_unknown = 1u;
        if ((view->first_failure_stage == 0u &&
             view->first_failure_reason == 0u) && failed != 0u) {
            view->first_failure_stage =
                volatile_journal->slots[i].failure_stage;
            view->first_failure_reason =
                volatile_journal->slots[i].failure_reason;
            for (uint32_t j = 0; j < 7u; ++j)
                view->first_failure_detail[j] =
                    volatile_journal->slots[i].detail[j];
        }
    }

    if (prefix.count == 0u) {
        view->status = prefix.tail == M1_LC2_JOURNAL_TAIL_CLEAR
            ? M1_LC2_RECOVERY_EMPTY
            : M1_LC2_RECOVERY_INCONSISTENT;
        return view->status;
    }

    copy_record(&volatile_journal->slots[prefix.count - 1u],
                &view->last_record);
    view->last_stage = view->last_record.stage;
    view->last_flags = view->last_record.flags;

    if (view->last_record.stage == M1_LC2_STAGE_ARMED &&
        (view->last_record.flags & M1_LC2_JOURNAL_FLAG_ARMED) == 0u) {
        view->status = M1_LC2_RECOVERY_INCONSISTENT;
        return view->status;
    }

    /* A FINISHED bit cannot stand in for the ARMED marker of record zero. */
    if (volatile_journal->slots[0].stage != M1_LC2_STAGE_ARMED ||
        (volatile_journal->slots[0].flags & M1_LC2_JOURNAL_FLAG_ARMED) == 0u) {
        view->status = M1_LC2_RECOVERY_INCONSISTENT;
        return view->status;
    }

    /* A collection mark is valid only on a record that is itself FINISHED. */
    if (collected_records != 0u) {
        uint32_t collected_without_finished = 0u;
        for (i = 0; i < prefix.count; ++i) {
            const uint32_t flags = volatile_journal->slots[i].flags;
            if ((flags & M1_LC2_JOURNAL_FLAG_COLLECTED) != 0u &&
                (flags & M1_LC2_JOURNAL_FLAG_FINISHED) == 0u)
                collected_without_finished = 1u;
        }
        if (collected_without_finished != 0u) {
            view->status = M1_LC2_RECOVERY_INCONSISTENT;
            return view->status;
        }
    }

    if (finished_records == 0u) {
        if (collected_records != 0u) {
            view->status = M1_LC2_RECOVERY_INCONSISTENT;
            return view->status;
        }
        view->status = saw_unknown != 0u
            ? M1_LC2_RECOVERY_OWNERSHIP_UNKNOWN
            : M1_LC2_RECOVERY_UNFINISHED;
        return view->status;
    }

    /*
     * Legal completion shapes:
     *   ... FINISHED                         -> NEEDS_COLLECTION
     *   ... FINISHED, FINISHED|COLLECTED     -> COLLECTED
     *   ... FINISHED|COLLECTED               -> COLLECTED
     * The final form permits a writer that saved its report before writing the
     * first finished record.  More records after a finished state, multiple
     * separate FINISHED states, or repeated collection markers are preserved
     * as inconsistent rather than guessed at.
     */
    if ((view->last_flags & M1_LC2_JOURNAL_FLAG_FINISHED) == 0u) {
        view->status = M1_LC2_RECOVERY_INCONSISTENT;
        return view->status;
    }
    if (finished_records == 1u) {
        if (saw_unknown != 0u) {
            view->status = M1_LC2_RECOVERY_OWNERSHIP_UNKNOWN;
            return view->status;
        }
        view->status = (view->last_flags & M1_LC2_JOURNAL_FLAG_COLLECTED) != 0u
            ? M1_LC2_RECOVERY_COLLECTED
            : M1_LC2_RECOVERY_NEEDS_COLLECTION;
        return view->status;
    }
    if (finished_records == 2u && first_finished + 1u == prefix.count - 1u &&
        (view->last_flags & M1_LC2_JOURNAL_FLAG_COLLECTED) != 0u &&
         (volatile_journal->slots[first_finished].flags &
         M1_LC2_JOURNAL_FLAG_COLLECTED) == 0u) {
        view->status = saw_unknown != 0u
            ? M1_LC2_RECOVERY_OWNERSHIP_UNKNOWN
            : M1_LC2_RECOVERY_COLLECTED;
        return view->status;
    }

    view->status = M1_LC2_RECOVERY_INCONSISTENT;
    return view->status;
}

int m1_lc2_recovery_can_start(const struct m1_lc2_recovery_view *view)
{
    if (view == NULL)
        return 0;
    return view->status == M1_LC2_RECOVERY_EMPTY ||
           view->status == M1_LC2_RECOVERY_COLLECTED;
}

enum m1_lc2_recovery_begin_result m1_lc2_recovery_begin_run(
    struct m1_lc2_journal *journal, uint32_t run_id)
{
    struct m1_lc2_recovery_view view;
    enum m1_lc2_recovery_status status;

    if (journal == NULL)
        return M1_LC2_RECOVERY_BEGIN_INVALID_ARGUMENT;
    status = m1_lc2_recovery_inspect(journal, &view);
    if (status == M1_LC2_RECOVERY_INVALID_ARGUMENT)
        return M1_LC2_RECOVERY_BEGIN_INVALID_ARGUMENT;
    if (!m1_lc2_recovery_can_start(&view))
        return M1_LC2_RECOVERY_BEGIN_PRIOR_STATE;
    (void)m1_lc2_journal_start(journal, run_id);
    return M1_LC2_RECOVERY_BEGIN_OK;
}

enum m1_lc2_journal_append_result m1_lc2_recovery_mark_collected(
    struct m1_lc2_journal *journal)
{
    struct m1_lc2_recovery_view view;
    struct m1_lc2_journal_event finished_collected = {0};

    if (journal == NULL ||
        m1_lc2_recovery_inspect(journal, &view) !=
            M1_LC2_RECOVERY_NEEDS_COLLECTION)
        return M1_LC2_JOURNAL_APPEND_INVALID_EVENT;
    finished_collected.stage = M1_LC2_STAGE_COMPLETE;
    finished_collected.flags = M1_LC2_JOURNAL_FLAG_FINISHED |
                               M1_LC2_JOURNAL_FLAG_COLLECTED;
    return m1_lc2_journal_append(journal, &finished_collected);
}
