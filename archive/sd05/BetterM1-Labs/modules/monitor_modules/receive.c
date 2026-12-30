#include "yl_slot.h"
#include "fixture.h"
#include <string.h>

int main(void) {
    static yl_slot_t slot;
    uint8_t packet[128];
    for (unsigned chunk = 1; chunk <= sizeof packet; ++chunk) {
        if (!yl_slot_begin_ref(&slot, sizeof ref, ref, sizeof ref)) return 1;
        for (unsigned pos = 0; pos < sizeof ref; pos += chunk) {
            unsigned n = sizeof ref - pos;
            if (n > chunk) n = chunk;
            memcpy(packet, ref + pos, n);
            if (!yl_slot_put(&slot, pos, packet, n)) return 2;
        }
        if (!yl_slot_finish(&slot) || memcmp(slot.data, ref, sizeof ref)) return 3;
        yl_slot_reset(&slot);
    }
    return 0;
}
