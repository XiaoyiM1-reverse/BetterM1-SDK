#ifndef CORE_M1_LC2_RECOVERY_H
#define CORE_M1_LC2_RECOVERY_H

#include "core/m1_lc2_journal.h"

/*
 * Read-only interpretation of the local Lab2-C journal and two narrow state
 * transitions around it.  This module has no device callbacks, MMIO, or card
 * access: inspecting an earlier run cannot touch an SD controller.
 *
 * An earlier prefix is evidence even when its state is unfinished or reports
 * unknown ownership.  Only an empty journal or a COLLECTED run permits
 * overwriting it through the helpers here.  "COLLECTED" is a caller's claim
 * that the report was saved; this module cannot verify a file-system write.
 */

enum m1_lc2_recovery_status {
    M1_LC2_RECOVERY_EMPTY = 0,
    /*
     * A valid prefix exists, but no record marks it finished and no record
     * reports unknown ownership.  The last trusted stage may be ARMED or any
     * later stage.  A partial or full tail does not make the valid prefix
     * unreadable.
     */
    M1_LC2_RECOVERY_UNFINISHED = 1,
    /* A FINISHED prefix was found; a report exists but is not collected yet. */
    M1_LC2_RECOVERY_NEEDS_COLLECTION = 2,
    /* A FINISHED prefix, optionally followed by one collection marker. */
    M1_LC2_RECOVERY_COLLECTED = 3,
    /*
     * A structurally valid prefix contains OWNERSHIP_UNKNOWN.  Even if a later
     * record claims completion, callers must not treat the bus as recovered.
     */
    M1_LC2_RECOVERY_OWNERSHIP_UNKNOWN = 4,
    /*
     * The valid prefix itself is not a state this writer produces, e.g. a
     * partial first record, an unfinished prefix with COLLECTED, a record
     * after the terminal state, or a terminal flag combination with no safe
     * interpretation.  Preserve it; do not overwrite or classify it as pass.
     */
    M1_LC2_RECOVERY_INCONSISTENT = 5,
    M1_LC2_RECOVERY_INVALID_ARGUMENT = 6
};

struct m1_lc2_recovery_view {
    enum m1_lc2_recovery_status status;
    uint32_t valid_records;
    enum m1_lc2_journal_tail tail;
    uint32_t run_id;
    uint32_t last_stage;
    uint32_t last_flags;
    /* The first valid prefix record that carries a failure indication. */
    uint32_t first_failure_stage;
    uint32_t first_failure_reason;
    uint32_t first_failure_detail[7];
    /* Copy of the final record in the trusted prefix; zero if there is none. */
    struct m1_lc2_journal_record last_record;
};

/*
 * Fill *view by reading only the valid journal prefix.  No memory is modified,
 * and a NULL argument produces M1_LC2_RECOVERY_INVALID_ARGUMENT.
 */
enum m1_lc2_recovery_status m1_lc2_recovery_inspect(
    const struct m1_lc2_journal *journal,
    struct m1_lc2_recovery_view *view);

/*
 * True only for EMPTY or COLLECTED.  FINISHED evidence must be reported and
 * collected first; unfinished, ownership-unknown and inconsistent logs must
 * be kept.  A NULL or unknown view is not allowed to start.
 */
int m1_lc2_recovery_can_start(const struct m1_lc2_recovery_view *view);

enum m1_lc2_recovery_begin_result {
    M1_LC2_RECOVERY_BEGIN_OK = 0,
    M1_LC2_RECOVERY_BEGIN_PRIOR_STATE = 1,
    M1_LC2_RECOVERY_BEGIN_INVALID_ARGUMENT = 2
};

/*
 * Journal-gated start: inspect first and only clear the old storage when it is
 * EMPTY or COLLECTED.  The journal must otherwise be idle/serialized as for
 * m1_lc2_journal_start().  On PRIOR_STATE not one byte of the journal is
 * changed.  Callers that need the reason should inspect before this helper.
 */
enum m1_lc2_recovery_begin_result m1_lc2_recovery_begin_run(
    struct m1_lc2_journal *journal, uint32_t run_id);

/*
 * Append a terminal FINISHED|COLLECTED record to a NEEDS_COLLECTION prefix,
 * leaving all earlier evidence intact.  This is only the local marker after a
 * caller has actually saved/reported the result; it does not perform or prove
 * that save.  It never converts an unfinished, inconsistent or ownership-
 * unknown prefix.  Returns the journal append result: INVALID_EVENT means the
 * view is not NEEDS_COLLECTION, while FULL/TAIL_INCOMPLETE mean that no safe
 * marker could be appended and the prior prefix remains readable.
 */
enum m1_lc2_journal_append_result m1_lc2_recovery_mark_collected(
    struct m1_lc2_journal *journal);

#endif
