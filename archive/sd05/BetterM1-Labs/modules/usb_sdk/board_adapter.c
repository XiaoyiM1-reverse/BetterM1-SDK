#include "bsp/m1_usb_physical.h"

extern int active_owner_ok(void);
extern int gate_attached(void);
extern void branch_event(unsigned);
extern volatile uint32_t gate_report[];

static bool owner(void) { return active_owner_ok()!=0; }
static bool attached(void) { return gate_report[6]==1 && gate_attached()!=0; }
static void sample(unsigned i,const m1_usb_sample_t *s) {
    gate_report[i]=s->main; gate_report[i+1]=s->phy;
    gate_report[i+2]=s->status; gate_report[i+3]=s->busy;
}
static void update(void) {
    const m1_usb_physical_status_t *s=m1_usb_physical_status();
    gate_report[34]=s->prepare; gate_report[35]=s->release;
    gate_report[36]=s->before; gate_report[37]=s->enabled; gate_report[38]=s->restored;
    gate_report[39]=s->timer_ctrl; gate_report[40]=s->initial_count; gate_report[41]=s->fault;
    sample(42,&s->initial); sample(46,&s->final);
}
bool board_hal(bm_fotg210_hal_t *out) { return m1_usb_physical_hal(out); }
bool board_prepare(void) {
    const m1_usb_access_t ops={owner,attached,branch_event};
    bool ok=m1_usb_physical_prepare(&ops);
    const m1_usb_physical_status_t *s=m1_usb_physical_status();
    update();
    gate_report[95]=s->valid;
    gate_report[96]=s->pre_main; gate_report[97]=s->pre_phy;
    gate_report[98]=s->reset_main; gate_report[99]=s->reset_phy;
    return ok;
}
bool board_clock_ok(void) {
    bool ok=m1_usb_physical_clock_ok();
    if (!ok) update();
    return ok;
}
int active_release(void) {
    bool ok=m1_usb_physical_release();
    update(); return ok;
}
void board_finish(void) {}
