/* Branches of generated code: small programs of blocks that jump to each other, loop, carry flags from one block to the next
 * and call each other, rewritten at random and announced, also while other threads run them. Each result is compared with the
 * same steps done in C. Then the speed of a loop.   Usage: branches [SECONDS] */
#include <libkern/OSCacheControl.h>
#include <pthread.h>
#include <signal.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <sys/mman.h>
#include <sys/time.h>
#include <time.h>
enum { MAXB = 24, W = 16, PROGS = 32 };
typedef struct { int kind, a, to, cond; uint32_t v; } blk;
typedef struct { uint32_t *m, seed; blk b[PROGS][MAXB]; int n[PROGS]; long bad, runs, changes; double end; } job;
static uint32_t rnd(job *j, uint32_t n) { uint32_t s = j->seed; s ^= s << 13; s ^= s >> 17; s ^= s << 5; j->seed = s; return s % n; }
static double now(void) { return clock_gettime_nsec_np(CLOCK_UPTIME_RAW) / 1e6; }
/* x0 value, x1 steps left; x2 scratch. Block k of program p begins at p * MAXB * W + k * W. */
static void emit(job *j, int p, int k, int announce)
{
    blk *b = &j->b[p][k]; uint32_t *m = j->m + (p * MAXB + k) * W, *i = m; int here = (p * MAXB + k) * W;
#define REL(t) ((p * MAXB + (t)) * W - (here + (int)(i - m)))
    *i++ = 0xf1000421;                                              /* subs x1, x1, #1 */
    *i++ = 0x54000040 | 1;                                          /* b.ne +2: go on */
    *i++ = 0xd65f03c0;                                              /* ret */
    *i++ = 0x91000000 | (b->v & 4095) << 10;                        /* add x0, x0, #v */
    switch (b->kind) {
    case 0: *i = 0x14000000 | (REL(b->to) & 0x3ffffff); i++; break; /* b to */
    case 1:                                                         /* cmp x0, #a; b.cond to; else the next */
        *i++ = 0xf100001f | (uint32_t)b->a << 10;
        *i = 0x54000000 | (uint32_t)(REL(b->to) & 0x7ffff) << 5 | (uint32_t)b->cond; i++;
        *i = 0x14000000 | (REL((k + 1) % j->n[p]) & 0x3ffffff); i++; break;
    case 2:                                                         /* the flags are read two branches later */
        *i++ = 0xd3401c02;                                          /* ubfx x2, x0, #0, #8 */
        *i++ = 0xf100005f | (uint32_t)(b->a & 255) << 10;           /* cmp x2, #a */
        *i++ = 0xb4000042;                                          /* cbz x2, +2 */
        *i++ = 0x14000001;                                          /* b +1 */
        *i++ = 0x9a800400 | (uint32_t)b->cond << 12;                /* csinc x0, x0, x0, cond: x0 += !cond */
        *i = 0x14000000 | (REL(b->to) & 0x3ffffff); i++; break;
    case 3: *i = 0x36000000 | (uint32_t)(b->a & 31) << 19 | (uint32_t)(REL(b->to) & 0x3fff) << 5; i++;   /* tbz w0, #a, to */
        *i++ = 0xd2400000; *i++ = 0xaa0003e0;                       /* eor x0, x0, #1; mov x0, x0 */
        *i = 0x14000000 | (REL((k + 1) % j->n[p]) & 0x3ffffff); i++; break;
    }
    if (announce) sys_icache_invalidate(m, (size_t)((char *)i - (char *)m));
}
static void shape(job *j, int p, int k)
{
    blk *b = &j->b[p][k]; static const int c[] = {0, 1, 2, 3, 8, 9, 10, 11, 12, 13};
    *b = (blk){(int)rnd(j, 4), (int)rnd(j, 4096), (int)rnd(j, (uint32_t)j->n[p]), c[rnd(j, 10)], rnd(j, 4096)};
}
static int holds(int c, uint64_t x, uint64_t y)
{
    int r; int64_t s = (int64_t)x, t = (int64_t)y;
    switch (c >> 1) { case 0: r = x == y; break; case 1: r = x >= y; break; case 4: r = x > y; break; case 5: r = s >= t; break; default: r = s > t; }
    return c & 1 ? !r : r;
}
static uint64_t model(job *j, int p, uint64_t x, uint64_t steps)
{
    for (int k = 0;;) {
        blk *b = &j->b[p][k];
        if (!--steps) return x;
        x += b->v & 4095;
        switch (b->kind) {
        case 0: k = b->to; break;
        case 1: k = holds(b->cond, x, (uint64_t)b->a) ? b->to : (k + 1) % j->n[p]; break;
        case 2: x += !holds(b->cond, x & 255, (uint64_t)(b->a & 255)); k = b->to; break;
        case 3: if (!(x >> (b->a & 31) & 1)) k = b->to; else { x ^= 1; k = (k + 1) % j->n[p]; } break;
        }
    }
}
static void *work(void *v)
{
    job *j = v;
    for (int p = 0; p < PROGS; p++) { j->n[p] = 1 + (int)rnd(j, MAXB); for (int k = 0; k < j->n[p]; k++) { shape(j, p, k); emit(j, p, k, 0); } }
    sys_icache_invalidate(j->m, PROGS * MAXB * W * 4);
    while (now() < j->end) for (int turn = 0; turn < 100; turn++) {
        int p = (int)rnd(j, PROGS);
        for (int q = 0; q < 3; q++) {
            uint64_t x = rnd(j, 100000), n = 1 + rnd(j, 3000), r = ((uint64_t (*)(uint64_t, uint64_t))(void *)(j->m + p * MAXB * W))(x, n);
            j->bad += r != model(j, p, x, n); j->runs++;
        }
        for (int q = (int)rnd(j, 3); q >= 0; q--) { int k = (int)rnd(j, (uint32_t)j->n[p]); shape(j, p, k); emit(j, p, k, 1); j->changes++; }
    }
    return 0;
}
static volatile long ticks;
static void tick(int s) { (void)s; ticks++; }
int main(int c, char **v)
{
    enum { T = 4 }; static job j[T]; pthread_t th[T]; double end = now() + 1000.0 * (c > 1 ? atof(v[1]) : 3);
    struct itimerval it = {{0, 700}, {0, 700}}; signal(SIGALRM, tick); setitimer(ITIMER_REAL, &it, 0);      /* interrupted everywhere */
    for (int k = 0; k < T; k++) {
        j[k].seed = 77 + (uint32_t)k * 1001; j[k].end = end;
        j[k].m = mmap(0, PROGS * MAXB * W * 4, 7, MAP_PRIVATE | MAP_ANON | MAP_JIT, -1, 0);
        if (j[k].m == MAP_FAILED) return 2;
        pthread_create(&th[k], 0, work, &j[k]);
    }
    long bad = 0, runs = 0, changes = 0;
    for (int k = 0; k < T; k++) { pthread_join(th[k], 0); bad += j[k].bad; runs += j[k].runs; changes += j[k].changes; }
    it = (struct itimerval){{0, 0}, {0, 0}}; setitimer(ITIMER_REAL, &it, 0);
    uint32_t loop[] = {0x8b010000, 0xca401c00, 0xf1000421, 0x54ffffa1, 0xd65f03c0};   /* add x0,x0,x1; eor x0,x0,x0,lsr #7; subs; b.ne; ret */
    for (int k = 0; k < 5; k++) j[0].m[k] = loop[k];
    sys_icache_invalidate(j[0].m, sizeof loop);
    double t = now(); ((uint64_t (*)(uint64_t, uint64_t))(void *)j[0].m)(1, 50000000); t = now() - t;
    printf("branches: %ld runs, %ld changes, %ld signals, %.2f ns for one turn of a loop, %ld wrong\n", runs, changes, ticks > 100 ? 100L : ticks, t / 50, bad);
    return bad != 0;
}
