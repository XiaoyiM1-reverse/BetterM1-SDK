/* Exercise both the file-backed word and loader-zeroed tail. */
static volatile int answer = 42;
static volatile unsigned calls;

int main(void)
{
    return calls++ == 0 ? answer : -1;
}
