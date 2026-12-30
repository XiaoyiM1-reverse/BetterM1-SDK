#include "sample.h"
#include <stdio.h>
#include <string.h>

#define CHECK(x) do { if (!(x)) { fprintf(stderr, "line %d: %s\n", __LINE__, #x); return 1; } } while (0)

int main(void)
{
    m1_usb_model_t m = {.clear = USB_MODEL_W1C, .status = 0x101u};
    unsigned char before[sizeof m];
    for (unsigned i = 0; i < 5; ++i) m.fifo[i].ps1 = 0x4001u + 2u*i;
    memcpy(before, &m, sizeof m);
    uint32_t value = 0;
    unsigned hits = 0;
    for (uint32_t off = 0; off < 0x500u; ++off) {
        value = UINT32_MAX;
        bool ok = usb_sample(&m, off, &value);
        if (off == 0x328u) {
            CHECK(ok && value == 0x101u);
        } else if (off >= 0x300u && off <= 0x320u && off % 8u == 0) {
            CHECK(ok && value == 0x4001u + (off - 0x300u)/4u);
        } else {
            CHECK(!ok && value == UINT32_MAX);
        }
        hits += ok;
    }
    CHECK(hits == 6);
    CHECK(usb_sample(&m, 0x328u, &value) && value == 0x101u);
    CHECK(!usb_sample(&m, 0x21000328u, &value));
    CHECK(!usb_sample(&m, UINT32_MAX, &value));
    CHECK(!usb_sample(NULL, 0x328u, &value));
    CHECK(!usb_sample(&m, 0x328u, NULL));
    CHECK(memcmp(before, &m, sizeof m) == 0);
    m.clear = USB_MODEL_W0C;
    CHECK(!usb_sample(&m, 0x300u, &value));
    m.clear = USB_MODEL_UNKNOWN;
    CHECK(!usb_sample(&m, 0x328u, &value) && value == 0x101u);
    printf("PASS: %u labels, snapshot unchanged, sizeof(model)=%zu\n", hits, sizeof m);
    return 0;
}
