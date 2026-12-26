/* crowd: eight threads in the same small loop. Prints the processor time used, in ms. Whatever the translator adds to a block (marks, counters) must
 * not make them wait for each other: tests/ahead.sh compares a process that marks its blocks with one that does not. */
#include <pthread.h>
#include <stdint.h>
#include <stdio.h>
#include <time.h>
static __attribute__((noinline)) uint32_t step(uint32_t x) { return x & 1 ? x * 3 + 1 : x >> 1; }
static void *work(void *p)
{
    uint32_t x = (uint32_t)(uintptr_t)p, sum = 0;
    for (int i = 0; i < 12000000; i++) { x = step(x); if (x < 2) x = (uint32_t)i | 1; sum += x; }
    return (void *)(uintptr_t)sum;
}
int main(void)
{
    pthread_t t[8];
    for (int k = 0; k < 8; k++) pthread_create(&t[k], NULL, work, (void *)(uintptr_t)(k + 27));
    for (int k = 0; k < 8; k++) pthread_join(t[k], NULL);
    printf("crowd %d\n", (int)(clock_gettime_nsec_np(CLOCK_PROCESS_CPUTIME_ID) / 1000000));
    return 0;
}
