#include "bsp/m1_usb_board.h"

m1_usb_board_report_t m1_usb_board_prepare(const m1_usb_board_evidence_t *evidence)
{
    m1_usb_board_report_t report = { M1_USB_BOARD_REQUIRED, M1_USB_BOARD_NO_BACKEND };
    if (!evidence || (evidence->verified & ~(uint32_t)M1_USB_BOARD_REQUIRED) ||
        (evidence->owner != M1_USB_OWNER_UNKNOWN && evidence->owner != M1_USB_OWNER_HOST &&
         evidence->owner != M1_USB_OWNER_EXCLUSIVE)) {
        /* Discard the entire snapshot on schema mismatch. */
        report.blockers |= M1_USB_BOARD_INVALID | M1_USB_BOARD_NOT_OWNED;
    } else {
        report.missing &= ~evidence->verified;
        if (evidence->owner != M1_USB_OWNER_EXCLUSIVE)
            report.blockers |= M1_USB_BOARD_NOT_OWNED;
    }
    if (report.missing) report.blockers |= M1_USB_BOARD_INCOMPLETE;
    return report;
}
