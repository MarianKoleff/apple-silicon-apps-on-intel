/* Generated code, rewritten at random and announced in every way: one instruction, the function, a stretch around it, whole
 * pages, a new mprotect, unmapped and mapped again. No call may ever run an older version. Then the time for announcing code
 * that has not run since: a page's JavaScript engine does that all the time.  Usage: announce [SECONDS] */
#include <libkern/OSCacheControl.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <sys/mman.h>
#include <time.h>
enum { P = 0x4000, PAGES = 24, N = PAGES * P / 4, F = 1500 };
static uint32_t *m, seed = 12345;
static int at[F], len[F]; static long want[F];
static uint32_t rnd(uint32_t n) { seed ^= seed << 13; seed ^= seed >> 17; seed ^= seed << 5; return seed % n; }
static double now(void) { return clock_gettime_nsec_np(CLOCK_UPTIME_RAW) / 1e6; }
static uint32_t add(uint32_t v) { return 0x91000000 | v << 10; }          /* add x0, x0, #v */
static void fill(int f) { want[f] = 0; for (int k = 0; k < len[f]; k++) { uint32_t v = rnd(4096); m[at[f] + k] = add(v); want[f] += v; } m[at[f] + len[f]] = 0xd65f03c0; }
static long call(int f) { return ((long (*)(long))(void *)(m + at[f]))(0); }
int main(int c, char **v)
{
    double end = now() + 1000.0 * (c > 1 ? atof(v[1]) : 3);
    m = mmap(0, PAGES * P, 7, MAP_PRIVATE | MAP_ANON | MAP_JIT, -1, 0);
    if (m == MAP_FAILED) return 2;
    int p = 0, n = 0;                                                      /* functions of 1 to 150 instructions, at any address, across pages */
    while (n < F) { len[n] = 1 + (int)rnd(rnd(8) ? 40 : 150); if (p + len[n] + 1 > N) break; at[n] = p; p += len[n] + 1 + (int)rnd(9); n++; }
    for (int f = 0; f < n; f++) fill(f);
    sys_icache_invalidate(m, PAGES * P);
    long bad = 0, calls = 0, writes = 0;
    while (now() < end) for (int turn = 0; turn < 200; turn++) {
        for (int k = 0; k < 40; k++) { int f = (int)rnd((uint32_t)n); bad += call(f) != want[f]; calls++; }
        int f = (int)rnd((uint32_t)n), how = (int)rnd(40); writes++;
        if (how < 16) {                                                    /* one instruction, only that one announced */
            int k = (int)rnd((uint32_t)len[f]); uint32_t x = rnd(4096), *i = m + at[f] + k;
            want[f] += (long)x - (*i >> 10 & 4095); *i = add(x); sys_icache_invalidate(i, 4);
        } else if (how < 30) { fill(f); sys_icache_invalidate(m + at[f], 4u * (unsigned)(len[f] + 1)); }
        else if (how < 36) {                                               /* several, one announcement around them */
            int g = f; while (g < n && g < f + 6) fill(g++);
            int a = at[f] - (int)rnd(300), b = at[g - 1] + len[g - 1] + 1 + (int)rnd(300);
            if (a < 0) a = 0; if (b > N) b = N; sys_icache_invalidate(m + a, 4u * (unsigned)(b - a));
        } else if (how < 38) { fill(f); sys_icache_invalidate(m, PAGES * P); }
        else {                                                             /* a page goes away and comes back with other code */
            int page = (int)rnd(PAGES), lo = page * P / 4, hi = lo + P / 4;
            munmap(m + lo, P);
            if (mmap(m + lo, P, 7, MAP_PRIVATE | MAP_ANON | MAP_JIT | MAP_FIXED, -1, 0) != m + lo &&
                mmap(m + lo, P, 7, MAP_PRIVATE | MAP_ANON | MAP_FIXED, -1, 0) != m + lo) return 3;
            for (int g = 0; g < n; g++) if (at[g] < hi && at[g] + len[g] + 1 > lo) { fill(g); sys_icache_invalidate(m + at[g], 4u * (unsigned)(len[g] + 1)); }
        }
        bad += call(f) != want[f];
    }
    for (int f = 0; f < n; f++) bad += call(f) != want[f];
    double t = now();
    for (int k = 0; k < 100; k++) for (int f = 0; f < n; f++) sys_icache_invalidate(m + at[f], 4u * (unsigned)(len[f] + 1));
    t = (now() - t) * 1e3 / (100.0 * n);
    for (int f = 0; f < n; f++) bad += call(f) != want[f];
    printf("announce: %d functions, %ld calls, %ld changes, %.2f us for announcing one again, %ld stale\n", n, calls, writes, t, bad);
    return bad != 0;
}
