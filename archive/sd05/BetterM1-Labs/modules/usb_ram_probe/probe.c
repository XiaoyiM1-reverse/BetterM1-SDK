/* 3.2-f2 preview only. One dormant task retained; no file or USB APIs. */
#include <stdint.h>
typedef uint32_t U;
#define MODE (*(volatile const U *)0xc146184cu)
#define EJECT (*(volatile const uint8_t *)0xc14ca470u)
#define NOW ((U (*)(void))0x191bf0)
#define WAIT ((int (*)(U))0x1967ec)
#define CREATE ((int (*)(U *))0x2eac)
#define START ((int (*)(U,U))0x312c)
#define DELETE ((int (*)(U))0x3048)
#define BEEP ((void (*)(U))0x14ebb4)
#define EXIT_TASK ((void (*)(void))0x32a0)
enum { STACK=8192, COUNT=3000, STEP=20, LIMIT=60000 };
enum { INIT, CREATE_ERROR, START_ERROR, DELETE_ERROR, RUNNING, TIME_LIMIT,
       SAMPLE_LIMIT, CLOCK_ERROR, WAIT_ERROR, GUARD_ERROR };
struct frame { U ms, before, eject, after; };
struct area {
    U low[8], stack[STACK/4], mid[8];
    U magic, version, cpsr, task, state, start, count, max_gap;
    struct frame samples[COUNT];
    U high[8];
};
_Static_assert(sizeof(struct area)==56320, "layout");
static struct area slot __attribute__((section(".yldata.usb"),aligned(32),used))={0};
#define RAM ((volatile struct area *)((uintptr_t)&slot+0x40000000u))
#define GUARD 0xb6115aa5u
#ifdef RECOVERY_TONE
#include "tone.h"
#endif

static void observe(void)
{
    volatile struct area *a=RAM;
    U start=NOW(), prev=0, result=SAMPLE_LIMIT;
#ifdef RECOVERY_TONE
    U phase=0, since=0, active=0;
#endif
    a->start=start;
    a->state=RUNNING;
    for (U i=0; i<COUNT; ++i) {
        for (U j=0; j<8; ++j) {
            if (a->low[j]!=GUARD || a->mid[j]!=GUARD || a->high[j]!=GUARD) {
                result=GUARD_ERROR;
                goto done;
            }
        }
        U ms=NOW()-start;
        if (ms<prev || ms>0x7fffffffu) { result=CLOCK_ERROR; break; }
        if (ms-prev>a->max_gap) a->max_gap=ms-prev;
        if (ms>=LIMIT) { result=TIME_LIMIT; break; }
        volatile struct frame *f=&a->samples[i];
        f->ms=ms;
        f->before=MODE;
        f->eject=EJECT;
        f->after=MODE;
        a->count=i+1;
#ifdef RECOVERY_TONE
        if (ms-prev>200 || f->before!=f->after || (f->before && f->before!=4)) {
            result=VETO; break;
        }
        /* 0: initial quiet, 1: await MSC, 2: MSC, 3: await zero, 4: recovery */
        if (phase==1 && f->before==4) { phase=2; active=0; }
        if (phase==3 && !f->before) { phase=4; active=0; }
        if ((phase==0 || phase==4) && f->before) { result=VETO; break; }
        if (phase==2 && !f->before) { result=VETO; break; }
        if (phase==0 || phase==2 || phase==4) {
            if (phase!=2 && !quiet()) active=0;
            else {
                if (!active) { active=1; since=ms; }
                if (ms-since >= (phase==4 ? 3000u : 1000u)) {
                    if (phase==4) { result=QUALIFIED; break; }
                    ++phase;
                }
            }
        }
#endif
        prev=ms;
        if (i+1<COUNT && WAIT(STEP)) { result=WAIT_ERROR; break; }
    }
done:
    a->state=result;
#ifdef RECOVERY_TONE
    U id=a->task;
    if (result==QUALIFIED && valid(id) && quiet()) POST(finish,&id,sizeof(id));
#endif
    EXIT_TASK(); /* B611 ext_tsk contract: task has no return LR. */
    __builtin_unreachable();
}

U yl_entry(U cpsr)
{
    volatile struct area *a=RAM;
    if ((cpsr&0x3fu)!=0x13u || a->magic || MODE) return 0;
    a->magic=0x31525355u; /* USR1 */
    a->version=1;
    a->cpsr=cpsr;
    a->state=INIT;
    for (U j=0;j<8;++j) a->low[j]=a->mid[j]=a->high[j]=GUARD;
    U pk[8]={0,0x21,(U)observe,0x13,STACK,0,0,(U)a->stack};
    int id=CREATE(pk);
    if (id<=0 || id>500) { a->state=CREATE_ERROR; return 0; }
    a->task=(U)id;
    if (START((U)id,0)) {
        a->state=DELETE((U)id) ? DELETE_ERROR : START_ERROR;
        return 0;
    }
#ifndef RECOVERY_TONE
    if (!MODE) BEEP(2); /* Worker only: START accepted, not a USB result. */
#endif
    return 1;
}
