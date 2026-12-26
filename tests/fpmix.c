/* Random programs of scalar floating point, integer and memory instructions with branches between them, on awkward numbers. The
 * translator keeps values and what it knows about them from one instruction to the next (jit_fp.inc), so single instructions are
 * not enough. Prints a hash of all registers, the memory and FPSR for every few programs: compare with HAO_INTERP=1.
 * fpmix [programs] [first seed]; with more arguments: a line for each program, its code, its registers before and after. */
#include <stdio.h>
#include <stdlib.h>
#include <stdint.h>
#include <string.h>
#include <pthread.h>
#include <sys/mman.h>
#include <libkern/OSCacheControl.h>

static uint64_t rs;
static uint32_t rnd(uint32_t n) { rs ^= rs << 13; rs ^= rs >> 7; rs ^= rs << 17; return (uint32_t)(rs >> 11) % n; }

typedef struct { uint64_t v[8][2]; uint64_t x[4]; uint64_t m[16]; uint64_t fpsr; } state;
static const uint64_t dv[] = {0, 1ull << 63, 0x3ff0000000000000, 0xbff0000000000000, 0x4004000000000000, 0x7fefffffffffffff, 0x7ff0000000000000,
    0xfff0000000000000, 0x7ff8000000000000, 0x7ff0000000000001, 0xfff8000000001234, 1, 0x000fffffffffffff, 0x0010000000000000, 0x41dfffffffc00000,
    0x41e0000000000000, 0xc1e0000000000000, 0x43e0000000000000, 0xc3e0000000000000, 0x3fd3333333333333, 0x40091eb851eb851f, 0x380fffffffffffff,
    0x47efffffffffffff, 0x20b0000000000000, 0x5f30000000000000, 0x0360000000000000, 0x40f86a0000000000, 0xc05edd2f1a9fbe77};
static const uint32_t sv[] = {0, 1u << 31, 0x3f800000, 0xbf800000, 0x40200000, 0x7f7fffff, 0x7f800000, 0xff800000, 0x7fc00000, 0x7f800001, 1, 0x007fffff,
    0x00800000, 0x4effffff, 0x4f000000, 0xcf000000, 0x26800000, 0x58800000, 0x0c800000, 0x3e99999a, 0x47c35000, 0xc2f6e979};
static uint64_t number(void)
{
    switch (rnd(6)) {
    case 0: return dv[rnd(sizeof dv / 8)];
    case 1: return sv[rnd(sizeof sv / 4)];
    case 2: { double d = (double)(int32_t)rnd(~0u) / 1024; uint64_t u; memcpy(&u, &d, 8); return u; }
    case 3: { float f = (float)(int32_t)rnd(~0u) / 1024; uint32_t u; memcpy(&u, &f, 4); return u; }
    case 4: return (uint64_t)rnd(~0u) << 32 | rnd(~0u);
    default: { double d = (double)rnd(1000); uint64_t u; memcpy(&u, &d, 8); return u; }
    }
}
static uint32_t insn(int left)
{
    uint32_t d = rnd(8), n = rnd(8), m = rnd(8), t = rnd(4) ? 1u << 22 : 0, x = 9 + rnd(4), y = 9 + rnd(4), z = 9 + rnd(4), sf = rnd(2);
    uint32_t c = rnd(14);
    static const uint8_t two[] = {0, 0, 1, 2, 2, 3, 3, 4, 5, 6, 7, 8};
    switch (rnd(24)) {
    case 0: case 1: case 2: case 3: case 4: case 5: return 0x1E200800 | t | m << 16 | (uint32_t)two[rnd(12)] << 12 | n << 5 | d;
    case 6: return 0x1E204000 | t | rnd(4) << 15 | n << 5 | d;                    /* FMOV FABS FNEG FSQRT */
    case 7: return t ? 0x1E624000 | n << 5 | d : 0x1E22C000 | n << 5 | d;         /* FCVT */
    case 8: case 9: return 0x1E202000 | t | m << 16 | n << 5 | rnd(2) << 4 | (rnd(4) ? 0 : 8);
    case 10: return 0x1E200C00 | t | m << 16 | c << 12 | n << 5 | d;              /* FCSEL */
    case 11: return 0x1E220000 | t | sf << 31 | rnd(2) << 16 | x << 5 | d;        /* SCVTF UCVTF */
    case 12: case 13: return 0x1E380000 | t | sf << 31 | (rnd(3) ? 0 : 1) << 16 | n << 5 | x;  /* FCVTZS FCVTZU */
    case 14: return 0x1E201000 | t | rnd(256) << 13 | d;                          /* FMOV immediate */
    case 15: return (t ? 0x9E660000 : 0x1E260000) | n << 5 | x;
    case 16: return (t ? 0x9E670000 : 0x1E270000) | x << 5 | d;
    case 17: return (t ? 0xFD400000 : 0xBD400000) | rnd(16) << 10 | 13 << 5 | d;  /* LDR */
    case 18: return (t ? 0xFD000000 : 0xBD000000) | rnd(16) << 10 | 13 << 5 | d;  /* STR */
    case 19: return (t ? 0x6D000000 : 0x2D000000) | (d != n && rnd(2) ? 1u << 22 : 0) | rnd(14) << 15 | n << 10 | 13 << 5 | d;    /* LDP STP */
    case 20: return 0x8B000000 | (rnd(2) ? 0x20000000 : 0) | z << 16 | y << 5 | x; /* ADD ADDS */
    case 21: return 0x1A9F07E0 | (c ^ 1) << 12 | x;                               /* CSET */
    case 22: return left > 3 ? 0x54000000 | (1 + rnd(3) + 1) << 5 | c : 0xD503201F;
    default: return rnd(2) ? 0x1F000000 | t | m << 16 | rnd(2) << 15 | rnd(8) << 10 | n << 5 | d : 0x1E25C000 | t | n << 5 | d;  /* FMADD FMSUB FRINTZ */
    }
}
__attribute__((noinline)) static void run(const void *code, state *s)
{
    __asm__ volatile("mov x14, %1\n mov x15, %0\n add x13, x14, #160\n"
        "ldp q0, q1, [x14]\n ldp q2, q3, [x14, #32]\n ldp q4, q5, [x14, #64]\n ldp q6, q7, [x14, #96]\n"
        "ldp x9, x10, [x14, #128]\n ldp x11, x12, [x14, #144]\n msr fpsr, xzr\n cmp x9, x10\n stp x14, x30, [sp, #-16]!\n blr x15\n"
        "ldp x14, x30, [sp], #16\n stp q0, q1, [x14]\n stp q2, q3, [x14, #32]\n stp q4, q5, [x14, #64]\n stp q6, q7, [x14, #96]\n"
        "stp x9, x10, [x14, #128]\n stp x11, x12, [x14, #144]\n mrs x15, fpsr\n str x15, [x14, #288]\n msr fpsr, xzr\n"
        : : "r"(code), "r"(s) : "x9", "x10", "x11", "x12", "x13", "x14", "x15", "x16", "x17", "x30", "v0", "v1", "v2", "v3", "v4", "v5", "v6", "v7",
        "memory", "cc");
}
int main(int c, char **v)
{
    int programs = c > 1 ? atoi(v[1]) : 6000;
    uint64_t seed = c > 2 ? strtoull(v[2], NULL, 0) : 1, all = 14695981039346656037ull, h = all;
    const size_t each = 256;
    uint8_t *mem = mmap(NULL, each * (size_t)programs, PROT_READ | PROT_WRITE | PROT_EXEC, MAP_PRIVATE | MAP_ANON | MAP_JIT, -1, 0);
    if (mem == MAP_FAILED) { perror("mmap"); return 1; }
    pthread_jit_write_protect_np(0);
    for (int p = 0; p < programs; p++) {
        uint32_t *w = (uint32_t *)(void *)(mem + each * (size_t)p);
        rs = (seed + (uint64_t)p) * 0x9E3779B97F4A7C15ull | 1; rnd(2); rnd(2);
        int n = 4 + (int)rnd(50);
        for (int k = 0; k < n; k++) w[k] = insn(n - k);
        w[n] = 0xD65F03C0;
        if (c > 3) { printf("%llu:", seed + (uint64_t)p); if (c > 4) for (int k = 0; k <= n; k++) printf(" %08x", w[k]); puts(""); }
    }
    pthread_jit_write_protect_np(1);
    sys_icache_invalidate(mem, each * (size_t)programs);
    for (int p = 0; p < programs; p++) {
        rs = (seed + (uint64_t)p) * 0xD1B54A32D192ED03ull | 1; rnd(2);
        for (int turn = 0; turn < 12; turn++) {
            state s;
            memset(&s, 0, sizeof s);
            for (int k = 0; k < 8; k++) s.v[k][0] = number(), s.v[k][1] = rnd(2) ? 0 : number();
            for (int k = 0; k < 4; k++) s.x[k] = rnd(3) ? number() : rnd(100);
            for (int k = 0; k < 16; k++) s.m[k] = number();
            state was = s;
            run(mem + each * (size_t)p, &s);
            if (c > 5) for (size_t k = 0; k < sizeof s / 8; k++) printf("%d.%zu %016llx %016llx\n", turn, k, ((unsigned long long *)&was)[k], ((unsigned long long *)&s)[k]);
            for (size_t k = 0; k < sizeof s / 8; k++) h = (h ^ ((uint64_t *)&s)[k]) * 1099511628211ull;
        }
        if (c > 3 || p % 100 == 99) { printf("%llu %016llx\n", seed + (uint64_t)p, (unsigned long long)h); if (c > 3) h = 14695981039346656037ull; }
    }
    return 0;
}
