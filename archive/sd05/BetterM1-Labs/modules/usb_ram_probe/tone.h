/* B620 Worker ABI. All page checks compare scalars; no page dereference. */
#define WORD(x) (*(volatile const U *)(uintptr_t)(x))
#define BYTE(x) (*(volatile const uint8_t *)(uintptr_t)(x))
#define POST ((int (*)(void (*)(U *),const U *,U))0x26c8c)
enum { VETO=10, QUALIFIED, CONSUMED };

static int quiet(void)
{
    return !MODE && WORD(0xc09bc0dcu)==0xc09b8088u && WORD(0xc09b7ee4u)==1 &&
        !WORD(0xc15147b4u) && !BYTE(0xc1514787u) && WORD(0xc15147c0u)!=2 &&
        !WORD(0xc15147b8u) && !BYTE(0xc1401123u) && BYTE(0xc14c76d2u)==1 &&
        !BYTE(0xc14c8dccu) && WORD(0xc14010d0u)==1 && !WORD(0xc1513908u) &&
        !WORD(0xc14098a0u) && !MODE;
}

static int valid(U id)
{
    volatile struct area *a=RAM;
    if (!id || id>500 || id!=a->task || a->magic!=0x31525355u ||
        a->state!=QUALIFIED || !a->count || a->count>COUNT) return 0;
    for (U j=0;j<8;++j)
        if (a->low[j]!=GUARD || a->mid[j]!=GUARD || a->high[j]!=GUARD) return 0;
    return NOW()-a->start-a->samples[a->count-1].ms<=200;
}

static void observe(void);
static void finish(U *arg)
{
    U id=*arg; /* Worker-owned copy of our four-byte token, not a USB buffer. */
    if (!valid(id)) return;
    U tcb=0xc15bc2b0u+0x74u*id;
    for (U i=0; i<30 && BYTE(tcb+0x23)!=8; ++i) if (WAIT(1)) return;
    if (BYTE(tcb+0x23)!=8 || WORD(tcb+0x14)!=(U)observe || !valid(id)) return;
    if (DELETE(id) || !valid(id)) return;
    RAM->state=CONSUMED;
    if (quiet()) BEEP(2);
}
