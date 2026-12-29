#include "bsp/m1_usb_board.h"
#include "bsp/m1_usb_session.h"
#include "m1_usb_model.h"
#include <stdio.h>

#define CHECK(expr) do { if (!(expr)) { \
    fprintf(stderr, "line %d: %s\n", __LINE__, #expr); return 1; \
} } while (0)

static void notify(void *user, const m1_usb_event_t *event, bool in_isr)
{
    (void)in_isr;
    if (event->type == M1_USB_RESET) ++*(unsigned *)user;
}

static int invalid(const m1_usb_board_evidence_t *e)
{
    const m1_usb_board_report_t r = m1_usb_board_prepare(e);
    return r.missing == M1_USB_BOARD_REQUIRED &&
           r.blockers == (M1_USB_BOARD_INVALID | M1_USB_BOARD_NOT_OWNED |
                          M1_USB_BOARD_INCOMPLETE | M1_USB_BOARD_NO_BACKEND);
}

int main(void)
{
    CHECK(m1_usb_session_next(1,1,9,9,10,10,1)==M1_USB_SERVICE);
    CHECK(m1_usb_session_next(0,0,10,10,10,10,0)==M1_USB_ISOLATE);
    CHECK(m1_usb_session_next(1,0,1,1,10,10,1)==M1_USB_END);
    CHECK(m1_usb_session_next(1,1,10,9,10,10,1)==M1_USB_END);
    CHECK(m1_usb_session_next(1,1,9,10,10,10,1)==M1_USB_END);
    CHECK(m1_usb_session_next(1,1,0,0,10,10,0)==M1_USB_EXHAUSTED);
    CHECK(m1_usb_session_next(1,1,0,0,0,10,1)==M1_USB_EXHAUSTED);
    m1_usb_board_evidence_t e = { UINT32_MAX, M1_USB_OWNER_EXCLUSIVE };
    CHECK(invalid(NULL));
    CHECK(invalid(&e));
    e.verified = M1_USB_BOARD_REQUIRED;
    e.owner = (m1_usb_board_owner_t)99;
    CHECK(invalid(&e));

    for (unsigned owner = M1_USB_OWNER_UNKNOWN; owner <= M1_USB_OWNER_EXCLUSIVE; ++owner) {
        e.owner = (m1_usb_board_owner_t)owner;
        for (e.verified = 0; e.verified <= M1_USB_BOARD_REQUIRED; ++e.verified) {
            const m1_usb_board_report_t r = m1_usb_board_prepare(&e);
            uint32_t expected = M1_USB_BOARD_NO_BACKEND;
            if (owner != M1_USB_OWNER_EXCLUSIVE) expected |= M1_USB_BOARD_NOT_OWNED;
            if (e.verified != M1_USB_BOARD_REQUIRED) expected |= M1_USB_BOARD_INCOMPLETE;
            CHECK(r.blockers == expected);
            CHECK((r.missing ^ e.verified) == M1_USB_BOARD_REQUIRED);
        }
    }

    /* Only this host test binds the injected register contract. */
    m1_usb_model_t model;
    m1_usb_model_init(&model);
    m1_usb_t dev = {0};
    unsigned resets = 0;
    model.clear = USB_MODEL_UNKNOWN;
    m1_usb_io_t io = m1_usb_model_io(&model);
    CHECK(!m1_usb_init(&dev, &io, 10, notify, &resets));
    model.clear = USB_MODEL_W0C;
    io = m1_usb_model_io(&model);
    CHECK(!m1_usb_init(&dev, &io, 10, notify, &resets));
    model.clear = USB_MODEL_W1C;
    io = m1_usb_model_io(&model);
    io.exclusive = false;
    CHECK(!m1_usb_init(&dev, &io, 10, notify, &resets));
    CHECK(!dev.initialized && !model.writes && !model.faults);
    io = m1_usb_model_io(&model);
    CHECK(m1_usb_init(&dev, &io, 10, notify, &resets));
    CHECK(m1_usb_connect(&dev, true));
    CHECK(m1_usb_model_reset(&model));
    m1_usb_poll(&dev);
    CHECK(resets == 1 && model.connected);
    const unsigned writes = model.writes;
    e.verified = M1_USB_BOARD_REQUIRED;
    e.owner = M1_USB_OWNER_EXCLUSIVE;
    CHECK(m1_usb_board_prepare(&e).blockers == M1_USB_BOARD_NO_BACKEND);
    CHECK(model.connected && model.writes == writes);
    CHECK(m1_usb_deinit(&dev));
    CHECK(!model.connected && !model.faults);
    return 0;
}
