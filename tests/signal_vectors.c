/* signal_vectors: a signal handler changes a vector register of the code it interrupted, at any point of a loop that keeps reading the register
 * and writing it back. Translated code has such registers in processor registers too: the change must reach those, or the loop writes the old value
 * back and never ends. (One that arrives inside an instruction that is about to write the register is lost: the handler makes it again each time.)
 * Integer, double and mixed loops. Prints "signal vectors ok N" (changes seen). */
#include <signal.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <sys/time.h>
#include <sys/ucontext.h>
#include <unistd.h>
static volatile int armed, tries;
static void change(int s, siginfo_t *i, void *p)
{
    (void)s; (void)i;
    if (!armed) return;
    if (++tries > 100000) { static const char m[] = "the change never arrives\n"; write(1, m, sizeof m - 1); _exit(1); }
    ucontext_t *u = p;
    double d[2] = {4.0, 4.0};
    memcpy(&u->uc_mcontext->__ns.__v[5], d, 16);
}
#define SETUP "movi v5.2d,#0\nfmov v6.2d,#1.0\nmovi v7.2d,#0\nmov w9,#1\nstr w9,[%0]\n"
int main(void)
{
    struct sigaction a = {.sa_sigaction = change, .sa_flags = SA_SIGINFO};
    sigaction(SIGALRM, &a, NULL);
    struct itimerval t = {{0, 150}, {0, 150}};
    setitimer(ITIMER_REAL, &t, NULL);
    int n = 0;
    for (int k = 0; k < 1500; k++) {
        double got[2] = {0};
        switch (k % 3) {
        case 0: __asm__ volatile(SETUP "1: orr v5.16b,v5.16b,v5.16b\nadd v5.2d,v5.2d,v7.2d\nmov v1.16b,v5.16b\neor v2.16b,v1.16b,v5.16b\norr v5.16b,v5.16b,v2.16b\nshl v3.4s,v5.4s,#3\n"
                                 "ext v5.16b,v5.16b,v5.16b,#0\nand v5.16b,v5.16b,v5.16b\nfmov x9,d5\ncbz x9,1b\nstr q5,[%1]" : : "r"(&armed), "r"(got) : "x9", "v1", "v2", "v3", "v5", "v6", "v7", "memory"); break;
        case 1: __asm__ volatile(SETUP "1: fadd d5,d5,d7\nfmul d5,d5,d6\nfmov d1,d5\nfadd d5,d1,d7\nfadd d2,d5,d6\nfmul d5,d5,d6\nfmov x9,d5\ncbz x9,1b\nstr q5,[%1]"
                                 : : "r"(&armed), "r"(got) : "x9", "v1", "v2", "v5", "v6", "v7", "memory"); break;
        default: __asm__ volatile(SETUP "1: fmul v5.2d,v5.2d,v6.2d\nfmla v5.2d,v7.2d,v6.2d\nfadd d1,d5,d7\nmov v5.16b,v5.16b\nfadd v5.2d,v5.2d,v7.2d\nadd v5.2d,v5.2d,v7.2d\nfmov x9,d5\ncbz x9,1b\nstr q5,[%1]"
                                  : : "r"(&armed), "r"(got) : "x9", "v1", "v5", "v6", "v7", "memory"); break;
        }
        armed = 0;
        if (got[0] != 4.0) { printf("round %d: %g\n", k, got[0]); return 1; }
        n++;
    }
    printf("signal vectors ok %d, %d signals\n", n, tries);
    return 0;
}
