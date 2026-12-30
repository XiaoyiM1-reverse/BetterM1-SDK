#include "services/debug.h"

/* No context, symbol references, strings or side effects in a release build. */
int main(void)
{
    int n = 0;
    BM_BREAK(&absent, ++n);
    BM_CHECKPOINT(&absent, ++n);
    BM_BREAK_IF(&absent, 1, ++n);
    BM_WATCH_U32(&absent, "watch_disabled", ++n);
    return n;
}
