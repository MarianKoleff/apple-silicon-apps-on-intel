/* floats: every fused multiply-add form and JavaScript's number-to-integer conversion on ordinary and extreme numbers, in all rounding modes, with and
 * without flush-to-zero. Prints one checksum of the results and FPSR per form and mode; run.sh compares
 * them with the same program under HAO_INTERP=1, which works each one out in C. */
#include <arm_neon.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
static uint64_t seed = 88172645463325252ull;
static uint64_t rnd(void) { seed ^= seed << 13; seed ^= seed >> 7; seed ^= seed << 17; return seed; }
static uint64_t pick64(void)
{
    uint64_t r = rnd(), s = r << 63, f = r >> 12;
    switch (rnd() % 12) {
    case 0: return s; case 1: return s | f; case 2: return s | 0x7ffull << 52;
    case 3: return s | 0x7ffull << 52 | f; case 4: return s | (1 + rnd() % 3) << 52 | (f & -(r >> 11 & 1));
    case 5: return s | (2046 - rnd() % 3) << 52 | f; case 6: return s | (490 + rnd() % 60) << 52 | f;
    case 7: return s | (1020 + rnd() % 6) << 52; default: return s | (1000 + rnd() % 50) << 52 | (f & ~0ull << rnd() % 52);
    }
}
static uint32_t pick32(void)
{
    uint32_t r = (uint32_t)rnd(), s = r << 31, f = r >> 9;
    switch (rnd() % 12) {
    case 0: return s; case 1: return s | f; case 2: return s | 255u << 23;
    case 3: return s | 255u << 23 | f; case 4: return s | (uint32_t)(1 + rnd() % 3) << 23 | (f & -(r >> 8 & 1));
    case 5: return s | (uint32_t)(254 - rnd() % 3) << 23 | f; case 6: return s | (uint32_t)(55 + rnd() % 20) << 23 | f;
    case 7: return s | (uint32_t)(124 + rnd() % 6) << 23; default: return s | (uint32_t)(115 + rnd() % 30) << 23 | (f & ~0u << rnd() % 23);
    }
}
#define FORMS(X) \
    X(0, "fmadd %d0,%d1,%d2,%d0") X(0, "fmsub %d0,%d1,%d2,%d0") X(0, "fnmadd %d0,%d1,%d2,%d0") X(0, "fnmsub %d0,%d1,%d2,%d0") \
    X(1, "fmadd %s0,%s1,%s2,%s0") X(1, "fmsub %s0,%s1,%s2,%s0") X(1, "fnmadd %s0,%s1,%s2,%s0") X(1, "fnmsub %s0,%s1,%s2,%s0") \
    X(0, "fmla %0.2d,%1.2d,%2.2d") X(0, "fmls %0.2d,%1.2d,%2.2d") X(0, "fmla %0.2d,%1.2d,%2.d[1]") X(0, "fmls %d0,%d1,%2.d[1]") \
    X(1, "fmla %0.4s,%1.4s,%2.4s") X(1, "fmls %0.4s,%1.4s,%2.4s") X(1, "fmla %0.2s,%1.2s,%2.2s") X(1, "fmls %0.2s,%1.2s,%2.2s") \
    X(1, "fmla %0.4s,%1.4s,%2.s[3]") X(1, "fmls %0.2s,%1.2s,%2.s[2]") X(1, "fmla %s0,%s1,%2.s[1]") \
    X(1, "frecps %0.4s,%1.4s,%2.4s") X(1, "frecps %0.2s,%1.2s,%2.2s") X(1, "frecps %s0,%s1,%s2") X(1, "frsqrts %0.4s,%1.4s,%2.4s")
int main(int argc, char **argv)
{
    int form = 0;
#define X(single, text) { \
        for (uint64_t mode = 0; mode < 8; mode++) { \
            uint64_t sum = 1469598103934665603ull; seed = 88172645463325252ull + form * 8 + mode; \
            for (int k = 0; k < 4000; k++) { \
                uint64_t v[3][2], fl = k & 1 ? 0x10 : 0; \
                for (int a = 0; a < 6; a++) v[a / 2][a % 2] = single ? pick32() | (uint64_t)pick32() << 32 : pick64(); \
                uint8x16_t d, n, m; memcpy(&d, v[0], 16); memcpy(&n, v[1], 16); memcpy(&m, v[2], 16); \
                uint64_t cr = (mode & 3) << 22 | (mode >> 2) << 24, out, live, r = rnd() & 15; \
                __asm__ volatile("msr fpcr,%5\nmsr fpsr,%6\ncmp %7,#7\n" text "\ncset %w3,hi\nmrs %4,fpsr\nmsr fpcr,xzr\nmsr fpsr,xzr" \
                    : "+w"(d), "+w"(n), "+w"(m), "=&r"(live), "=&r"(out) : "r"(cr), "r"(fl), "r"(r) : "cc"); \
                fl = (out & 0x9f) | (live != (r > 7)) << 12; \
                memcpy(v[0], &d, 16); uint64_t w[3] = {v[0][0], v[0][1], fl}; \
                for (int a = 0; a < 3; a++) { sum ^= w[a]; sum *= 1099511628211ull; sum ^= sum >> 29; } \
                if (argc > 2 && form == atoi_(argv[1]) && (int)mode == atoi_(argv[2])) \
                    printf("%d %016llx %016llx %02llx\n", k, v[0][0], v[0][1], fl); \
            } \
            printf("%s %llu %016llx\n", text, mode, sum); \
        } form++; }
#define atoi_(s) ({ int q = 0; for (const char *c_ = s; *c_; c_++) q = q * 10 + *c_ - '0'; q; })
    FORMS(X)
    for (uint64_t mode = 0; mode < 8; mode++) {           /* FJCVTZS: result, Z and FPSR */
        uint64_t sum = 1469598103934665603ull; seed = 991 + mode;
        for (int k = 0; k < 40000; k++) {
            uint64_t v = k % 3 ? pick64() : (rnd() << 63) | (1045 + rnd() % 70) << 52 | (rnd() >> 12 & ~0ull << rnd() % 52), w, f, z, cr = (mode & 3) << 22 | (mode >> 2) << 24, fl = k & 1 ? 0x10 : 0;
            if (k % 7 == 0) { double d = (double)(int32_t)rnd() + (k % 2 ? 0 : (double)(rnd() % 4) / 4); memcpy(&v, &d, 8); }
            if (k % 11 == 0) { double d = (rnd() & 1 ? 1 : -1) * (2147483648.0 + (double)(int)(rnd() % 9 - 4) / 2); memcpy(&v, &d, 8); }
            __asm__ volatile("msr fpcr,%4\nmsr fpsr,%5\nfmov d0,%3\nfjcvtzs %w0,d0\nmrs %1,nzcv\nmrs %2,fpsr\nmsr fpcr,xzr\nmsr fpsr,xzr"
                : "=&r"(w), "=&r"(z), "=&r"(f) : "r"(v), "r"(cr), "r"(fl) : "cc", "d0");
            uint64_t u[3] = {w, z, f & 0x9f};
            for (int a = 0; a < 3; a++) { sum ^= u[a]; sum *= 1099511628211ull; sum ^= sum >> 29; }
            if (argc > 2 && form == atoi_(argv[1]) && (int)mode == atoi_(argv[2])) printf("%d %016llx %08llx %llx %llx\n", k, v, w, z >> 28, f);
        }
        printf("fjcvtzs %llu %016llx\n", mode, sum);
    }
    return 0;
}
