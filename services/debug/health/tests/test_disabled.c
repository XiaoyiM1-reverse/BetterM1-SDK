#include <services/health.h>

int main(void)
{
    int n = 0;
    BM_HEALTH_SAMPLE(&absent, ++n, ++n, ++n);
    BM_HEALTH_STACK(&absent, buffer, ++n, ++n);
    return n;
}
