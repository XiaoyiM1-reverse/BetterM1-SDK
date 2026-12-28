#ifndef CORE_M1_LC2_JOURNAL_H
#define CORE_M1_LC2_JOURNAL_H

#include <stdint.h>

/*
 * Crash-consistent record store for the single-shot Lab2-C experiment.
 *
 * This is only the journal mechanism.  It does not acquire the SD host, touch
 * an SD card, or prove that any recorded operation happened.  The caller must
 * place the journal in a fixed non-cacheable RAM mapping, keep that mapping
 * out of normal initialisation, and serialize start()/append() calls.
 *
 * The on-image representation is an append-only array of fixed little-endian
 * records.  Each committed record carries a checksum in its last word.  A
 * zero checksum means that the slot is not committed.  Readers accept only a
 * contiguous prefix starting at sequence zero.  A partial or corrupt next
 * slot is reported as an incomplete tail; records after it are never used.
 */

#define M1_LC2_JOURNAL_MAGIC       0x4a32434cu /* "LC2J" as stored bytes */
#define M1_LC2_JOURNAL_VERSION     1u
#define M1_LC2_JOURNAL_SLOTS       32u
#define M1_LC2_JOURNAL_WORDS       16u
#define M1_LC2_JOURNAL_BYTES       (M1_LC2_JOURNAL_SLOTS * M1_LC2_JOURNAL_WORDS * 4u)

/* Stage labels from docs/boot04/lab2c_oneshot_design.md; not enforced. */
enum m1_lc2_journal_stage {
    M1_LC2_STAGE_ARMED = 1,
    M1_LC2_STAGE_PRE_SNAPSHOT = 2,
    M1_LC2_STAGE_HANDOFF = 3,
    M1_LC2_STAGE_INIT = 4,
    M1_LC2_STAGE_READ = 5,
    M1_LC2_STAGE_RESTORE = 6,
    M1_LC2_STAGE_REPORT = 7,
    M1_LC2_STAGE_RECOVER = 8,
    M1_LC2_STAGE_COMPLETE = 9
};

#define M1_LC2_JOURNAL_FLAG_ARMED              0x00000001u
#define M1_LC2_JOURNAL_FLAG_FINISHED           0x00000002u
#define M1_LC2_JOURNAL_FLAG_COLLECTED          0x00000004u
#define M1_LC2_JOURNAL_FLAG_OWNERSHIP_UNKNOWN  0x00000008u
#define M1_LC2_JOURNAL_FLAG_RESTORE_PROVEN     0x00000010u

struct m1_lc2_journal_record {
    uint32_t magic;
    uint32_t version;
    uint32_t sequence;
    uint32_t run_id;
    uint32_t stage;
    uint32_t flags;
    uint32_t failure_stage;
    uint32_t failure_reason;
    uint32_t detail[7];
    uint32_t checksum; /* written last; zero means not committed */
};

struct m1_lc2_journal {
    struct m1_lc2_journal_record slots[M1_LC2_JOURNAL_SLOTS];
};

/* The payload supplied by the caller; the journal owns identity and ordering. */
struct m1_lc2_journal_event {
    uint32_t stage;
    uint32_t flags;
    uint32_t failure_stage;
    uint32_t failure_reason;
    uint32_t detail[7];
};

enum m1_lc2_journal_tail {
    M1_LC2_JOURNAL_TAIL_CLEAR = 0,
    M1_LC2_JOURNAL_TAIL_INCOMPLETE = 1,
    M1_LC2_JOURNAL_TAIL_FULL = 2
};

struct m1_lc2_journal_prefix {
    uint32_t count;
    uint32_t run_id; /* zero when count is zero */
    enum m1_lc2_journal_tail tail;
};

enum m1_lc2_journal_append_result {
    M1_LC2_JOURNAL_APPEND_OK = 0,
    M1_LC2_JOURNAL_APPEND_FULL = 1,
    M1_LC2_JOURNAL_APPEND_TAIL_INCOMPLETE = 2,
    M1_LC2_JOURNAL_APPEND_NOT_STARTED = 3,
    M1_LC2_JOURNAL_APPEND_INVALID_EVENT = 4
};

/*
 * Inspect committed records.  The first invalid, nonzero slot ends the prefix
 * and is reported as TAIL_INCOMPLETE.  A following all-zero slot is CLEAR.
 * No memory is modified by this call.
 */
void m1_lc2_journal_prefix(const struct m1_lc2_journal *journal,
                           struct m1_lc2_journal_prefix *prefix);

/*
 * Begin a new run.  This first invalidates and clears all old records; callers
 * must collect an older run before starting another.  The new run starts with
 * one committed ARMED record carrying run_id.  A power loss during this call
 * yields no valid record or an incomplete tail, never a mixed old prefix.
 */
enum m1_lc2_journal_append_result
m1_lc2_journal_start(struct m1_lc2_journal *journal, uint32_t run_id);

/*
 * Append the next record.  The caller cannot choose the sequence/run identity.
 * An incomplete previous tail is never overwritten; it is preserved for
 * recovery and the append is refused.
 */
enum m1_lc2_journal_append_result
m1_lc2_journal_append(struct m1_lc2_journal *journal,
                      const struct m1_lc2_journal_event *event);

/*
 * Return a committed record by sequence, or null if it is outside the valid
 * prefix.  Records are read-only here.  A caller may read raw fields only
 * after checking the prefix; the journal does not make concurrent access safe.
 */
const struct m1_lc2_journal_record *
m1_lc2_journal_record(const struct m1_lc2_journal *journal, uint32_t sequence);

#endif
