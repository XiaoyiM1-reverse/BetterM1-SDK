#include "betterm1/crash.h"

#define CHECK(expr) do { if (!(expr)) return __LINE__; } while (0)

int main(void)
{
    static bm_crash_record_t record;
    bm_crash_identity_t id;
    id.session_id = 123;
    for (unsigned i = 0; i < 32; ++i) id.build_id[i] = (uint8_t)i;
    static bm_crash_frame_t f = {0, 0x015e4000, 0x015e4004, 0x415f4000, 0xd3, 5, 0xdeadbeef};
    CHECK(!bm_crash_capture(&record, &id, &f));
    f.kind = BM_CRASH_DATA_ABORT;
    CHECK(!bm_crash_capture(0, &id, &f));
    CHECK(!bm_crash_capture(&record, 0, &f));
    CHECK(!bm_crash_capture(&record, &id, 0));
    CHECK(bm_crash_capture(&record, &id, &f));
    f.pc = 0;
    CHECK(!bm_crash_capture(&record, &id, &f));
    /* Golden vector shared with YILink test_crash, CRC from zlib. */
    static const uint8_t expected[] = {
        'B','M','C','R',1,0,80,0,
        0,1,2,3,4,5,6,7,8,9,10,11,12,13,14,15,
        16,17,18,19,20,21,22,23,24,25,26,27,28,29,30,31,
        123,0,0,0,3,0,0,0,0,0x40,0x5e,1,4,0x40,0x5e,1,
        0,0x40,0x5f,0x41,0xd3,0,0,0,5,0,0,0,0xef,0xbe,0xad,0xde,
        0,0,0,0,0x90,0x42,0x58,0x8c
    };
    _Static_assert(sizeof expected == BM_CRASH_SIZE, "vector size");
    for (unsigned i = 0; i < BM_CRASH_SIZE; ++i) CHECK(record.bytes[i] == expected[i]);
    return 0;
}
