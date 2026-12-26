/* A signal handler that diverts the interrupted code, as Go does to share a processor between its tasks: it stores
 * the interrupted lr below sp and lets the program go on in `pause_here`, which saves every register it uses and returns
 * to the interrupted instruction. The interrupted code then has to give the right answer. */
#include <pthread.h>
#include <signal.h>
#include <stdatomic.h>
#include <stdint.h>
#include <stdio.h>
#include <sys/ucontext.h>
#include <unistd.h>
extern char code_start[], code_end[];
extern uint64_t work(uint64_t rounds);
extern void pause_here(void);
static atomic_int diverted, outside, done;
/* work: prologues and epilogues with sp updates, memory, flags. x30 pushed and popped all the time. */
__asm__(".text\n.p2align 2\n.globl _code_start\n_code_start:\n"
        "_leaf:\n stp x29, x30, [sp, #-32]!\n mov x29, sp\n str x1, [sp, #16]\n add x0, x0, x1\n eor x0, x0, x0, lsl #13\n eor x0, x0, x0, lsr #7\n"
        " eor x0, x0, x0, lsl #17\n ldr x2, [sp, #16]\n subs x2, x2, x1\n b.ne Lbad1\n ldp x29, x30, [sp], #32\n ret\nLbad1: brk #1\n"
        ".globl _work\n_work:\n stp x29, x30, [sp, #-48]!\n mov x29, sp\n stp x19, x20, [sp, #16]\n str x21, [sp, #32]\n mov x19, x0\n mov x0, #1\n mov x20, #0\n"
        "1: mov x1, x20\n bl _leaf\n str x0, [sp, #-16]!\n ldr x21, [sp], #16\n cmp x21, x0\n b.ne Lbad2\n add x20, x20, #1\n cmp x20, x19\n b.lo 1b\n"
        " ldr x21, [sp, #32]\n ldp x19, x20, [sp, #16]\n ldp x29, x30, [sp], #48\n ret\nLbad2: brk #1\n.globl _code_end\n_code_end:\n"
        /* entered with lr = the interrupted pc and the old lr at [sp]; x27 is given up, as in Go */
        ".globl _pause_here\n_pause_here:\n stp x0, x1, [sp, #-32]!\n mrs x0, nzcv\n str x0, [sp, #16]\n msr nzcv, xzr\n ldr x0, [sp, #16]\n msr nzcv, x0\n ldp x0, x1, [sp], #32\n"
        " mov x27, x30\n ldr x30, [sp], #16\n br x27\n");
static void handler(int s, siginfo_t *i, void *c)
{
    (void)s; (void)i;
    _STRUCT_ARM_THREAD_STATE64 *r = &((ucontext_t *)c)->uc_mcontext->__ss;
    if (r->__pc < (uint64_t)code_start || r->__pc >= (uint64_t)code_end) { outside++; return; }
    r->__sp -= 16;
    *(uint64_t *)r->__sp = r->__lr;
    r->__lr = r->__pc;
    r->__pc = (uint64_t)pause_here;
    diverted++;
}
static void *run(void *a)
{
    static char stack[65536];
    stack_t alt = {.ss_sp = stack, .ss_size = sizeof stack};
    sigaltstack(&alt, 0);   /* the handler writes below the interrupted sp: it needs a stack of its own */
    *(uint64_t *)a = work(30000000); done = 1;
    return 0;
}
int main(void)
{
    uint64_t right = 1, got = 0;
    for (uint64_t k = 0; k < 30000000; k++) { right += k; right ^= right << 13; right ^= right >> 7; right ^= right << 17; }
    struct sigaction sa = {.sa_sigaction = handler, .sa_flags = SA_SIGINFO | SA_ONSTACK | SA_RESTART};
    sigaction(SIGURG, &sa, 0);
    pthread_t t;
    pthread_create(&t, 0, run, &got);
    while (!done) { pthread_kill(t, SIGURG); usleep(50); }
    pthread_join(t, 0);
    printf("divert %s, %d times\n", got == right && diverted > 100 ? "ok" : "WRONG", diverted);
}
