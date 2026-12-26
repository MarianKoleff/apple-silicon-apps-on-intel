/* pairs: LDP and STP of two registers are one 16-byte move in translated code. ARM promises each half to be whole (single-copy atomic
 * when aligned to 8), also across a cache line or a page: threads write two values over each other while others read. */
#include <pthread.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <time.h>
#define A 0x1111111111111111ull
#define B 0xEEEEEEEEEEEEEEEEull
static _Alignas(16384) char buf[49152];
static volatile int stop;
static char *volatile at = buf + 64;
static void *put(void *x)
{
    while (!stop) {
        char *p = at;
        for (int k = 0; k < 200; k++) {
            if (x) __asm__ volatile("stp %1, %1, [%0]\n\tstp %2, %2, [%0]" :: "r"(p), "r"(A), "r"(B) : "memory");
            else __asm__ volatile("str %1, [%0]\n\tstr %1, [%0, #8]\n\tstr %2, [%0]\n\tstr %2, [%0, #8]" :: "r"(p), "r"(A), "r"(B) : "memory");
        }
    }
    return NULL;
}
int main(void)
{
    long wrong = 0, mixed = 0, n = 0;
    for (int pair = 0; pair < 2; pair++) {
        pthread_t t[2];
        stop = 0;
        for (int k = 0; k < 2; k++) pthread_create(&t[k], NULL, put, (void *)(long)pair);
        for (int o = 0; o < 512; o++) {
            char *p = buf + (o & 256 ? 16384 : 4096) - 64 + (o & 15) * 8;
            for (int k = 0; k < 16; k += 8) *(volatile uint64_t *)(p + k) = A;
            at = p;
            for (int k = 0; k < 5000; k++) {
                uint64_t a, b;
                if (k & 1) __asm__ volatile("ldp %0, %1, [%2]" : "=&r"(a), "=&r"(b) : "r"(p) : "memory");
                else __asm__ volatile("ldr %0, [%2]\n\tldr %1, [%2, #8]" : "=&r"(a), "=&r"(b) : "r"(p) : "memory");
                n++;
                wrong += (a != A && a != B) || (b != A && b != B);
                mixed += a != b;
            }
        }
        stop = 1;
        for (int k = 0; k < 2; k++) pthread_join(t[k], NULL);
    }
    printf("pairs: %ld read, %s of two writers seen, %ld wrong\n", n, mixed ? "halves" : "no halves", wrong);
    return wrong != 0;
}
