/* plain_ops: instructions the translator once left to the interpreter, one call each: SHA-1 and SHA-256, LDAPUR and STLUR in every
 * size, NZCV read and written, prefetch, pairwise minimum and maximum. Random operands, live registers around them. Prints one checksum per form; run.sh compares
 * them with the same program under HAO_INTERP=1. */
#include <stdint.h>
#include <stdio.h>
#include <string.h>
static uint64_t seed = 88172645463325252ull;
static uint64_t rnd(void) { seed ^= seed << 13; seed ^= seed >> 7; seed ^= seed << 17; return seed; }
static uint64_t sum;
static void add(const void *p, size_t n) { const uint8_t *b = p; while (n--) { sum ^= *b++; sum *= 1099511628211ull; sum ^= sum >> 29; } }
typedef struct { uint64_t v[2]; } vec;
#define VEC(name, text) { sum = 14695981039346656037ull; for (int k = 0; k < 20000; k++) { vec d = {{rnd(), rnd()}}, n = {{rnd(), rnd()}}, m = {{rnd(), rnd()}}; uint64_t c = rnd() & 15, x = rnd(), y; \
    __asm__ volatile("ldr q0,[%1]\nldr q1,[%2]\nldr q2,[%3]\nadd x9,%5,#1\ncmp %4,#7\n" text "\ncset %w0,hi\nadd %0,%0,x9\nstr q0,[%1]\nstr q1,[%2]" \
        : "=&r"(y) : "r"(&d), "r"(&n), "r"(&m), "r"(c), "r"(x) : "x9", "v0", "v1", "v2", "cc", "memory"); add(&d, 16); add(&n, 16); add(&y, 8); } printf("%-10s %016llx\n", name, sum); }
#define MEM(name, text) { sum = 14695981039346656037ull; for (int k = 0; k < 20000; k++) { uint8_t b[600]; for (int q = 0; q < 600; q += 8) { uint64_t r = rnd(); memcpy(b + q, &r, 8); } \
    uint64_t x = rnd(), y = rnd() & 15, *p = (uint64_t *)(b + 288); \
    __asm__ volatile("mov x10,%2\nmov x9,%0\ncmp %1,#7\n" text "\ncset w11,hi\nadd %0,x9,x11\nadd %1,x10,x9" : "+r"(x), "+r"(y) : "r"(p) : "x9", "x10", "x11", "cc", "memory"); \
    y -= (uint64_t)p; add(&x, 8); add(&y, 8); add(b, 600); } printf("%-10s %016llx\n", name, sum); }
__attribute__((target("sha2,rcpc-immo"))) int main(void)
{
    VEC("sha1c", "sha1c q0,s1,v2.4s") VEC("sha1p", "sha1p q0,s1,v2.4s") VEC("sha1m", "sha1m q0,s1,v2.4s")
    VEC("sha1su0", "sha1su0 v0.4s,v1.4s,v2.4s") VEC("sha1h", "sha1h s0,s1") VEC("sha1su1", "sha1su1 v0.4s,v1.4s")
    VEC("sha256h", "sha256h q0,q1,v2.4s") VEC("sha256h2", "sha256h2 q0,q1,v2.4s") VEC("sha256h same", "sha256h q0,q0,v0.4s") VEC("sha256h2 same", "sha256h2 q1,q0,v1.4s")
    VEC("sha256su0", "sha256su0 v0.4s,v1.4s") VEC("sha256su1", "sha256su1 v0.4s,v1.4s,v2.4s") VEC("sha256su1 same", "sha256su1 v0.4s,v0.4s,v0.4s")
    MEM("ldapur", "ldapur x9,[x10,#-13]") MEM("ldapur w", "ldapur w9,[x10,#255]") MEM("ldapurh", "ldapurh w9,[x10,#-256]") MEM("ldapurb", "ldapurb w9,[x10,#3]")
    MEM("ldapursw", "ldapursw x9,[x10,#5]") MEM("ldapursh", "ldapursh w9,[x10,#6]") MEM("ldapursh x", "ldapursh x9,[x10,#7]") MEM("ldapursb", "ldapursb w9,[x10]") MEM("ldapursb x", "ldapursb x9,[x10,#1]")
    MEM("ldapur base", "mov x11,x10\nldapur x10,[x10,#8]\nadd x9,x9,x10\nmov x10,x11") MEM("ldapur zr", "ldapur xzr,[x10,#8]")
    MEM("stlur", "stlur x9,[x10,#-8]") MEM("stlur w", "stlur w9,[x10,#4]") MEM("stlurh", "stlurh w9,[x10,#-2]") MEM("stlurb", "stlurb w9,[x10,#9]") MEM("stlur zr", "stlur xzr,[x10,#16]")
    MEM("nzcv", "mrs x11,nzcv\nadd x9,x9,x11\nmsr nzcv,x9") MEM("nzcv all", "msr nzcv,x9\nmrs x9,nzcv") MEM("nzcv keeps", "adds x9,x9,x9\nmrs x11,nzcv\nadc x9,x9,x11")
    VEC("umaxp 16b", "umaxp v0.16b,v1.16b,v2.16b") VEC("umaxp 8b", "umaxp v0.8b,v1.8b,v2.8b") VEC("umaxp 8h", "umaxp v0.8h,v1.8h,v2.8h") VEC("umaxp 4h", "umaxp v0.4h,v1.4h,v2.4h") VEC("umaxp 4s", "umaxp v0.4s,v1.4s,v2.4s") VEC("umaxp 2s", "umaxp v0.2s,v1.2s,v2.2s")
    VEC("umaxp 16b same", "umaxp v0.16b,v1.16b,v1.16b") VEC("umaxp 8b same", "umaxp v0.8b,v1.8b,v1.8b") VEC("umaxp 8h same", "umaxp v0.8h,v1.8h,v1.8h") VEC("umaxp 4s same", "umaxp v0.4s,v1.4s,v1.4s") VEC("umaxp in place", "umaxp v0.16b,v1.16b,v0.16b\nfmov x9,d0")
    VEC("uminp 16b", "uminp v0.16b,v1.16b,v2.16b") VEC("uminp 8b", "uminp v0.8b,v1.8b,v2.8b") VEC("uminp 8h", "uminp v0.8h,v1.8h,v2.8h") VEC("uminp 4h", "uminp v0.4h,v1.4h,v2.4h") VEC("uminp 4s", "uminp v0.4s,v1.4s,v2.4s") VEC("uminp 2s", "uminp v0.2s,v1.2s,v2.2s")
    VEC("uminp 16b same", "uminp v0.16b,v1.16b,v1.16b") VEC("uminp 8b same", "uminp v0.8b,v1.8b,v1.8b") VEC("uminp 8h same", "uminp v0.8h,v1.8h,v1.8h") VEC("uminp 4s same", "uminp v0.4s,v1.4s,v1.4s") VEC("uminp in place", "uminp v0.16b,v1.16b,v0.16b\nfmov x9,d0")
    VEC("smaxp 16b", "smaxp v0.16b,v1.16b,v2.16b") VEC("smaxp 8b", "smaxp v0.8b,v1.8b,v2.8b") VEC("smaxp 8h", "smaxp v0.8h,v1.8h,v2.8h") VEC("smaxp 4h", "smaxp v0.4h,v1.4h,v2.4h") VEC("smaxp 4s", "smaxp v0.4s,v1.4s,v2.4s") VEC("smaxp 2s", "smaxp v0.2s,v1.2s,v2.2s")
    VEC("smaxp 16b same", "smaxp v0.16b,v1.16b,v1.16b") VEC("smaxp 8b same", "smaxp v0.8b,v1.8b,v1.8b") VEC("smaxp 8h same", "smaxp v0.8h,v1.8h,v1.8h") VEC("smaxp 4s same", "smaxp v0.4s,v1.4s,v1.4s") VEC("smaxp in place", "smaxp v0.16b,v1.16b,v0.16b\nfmov x9,d0")
    VEC("sminp 16b", "sminp v0.16b,v1.16b,v2.16b") VEC("sminp 8b", "sminp v0.8b,v1.8b,v2.8b") VEC("sminp 8h", "sminp v0.8h,v1.8h,v2.8h") VEC("sminp 4h", "sminp v0.4h,v1.4h,v2.4h") VEC("sminp 4s", "sminp v0.4s,v1.4s,v2.4s") VEC("sminp 2s", "sminp v0.2s,v1.2s,v2.2s")
    VEC("sminp 16b same", "sminp v0.16b,v1.16b,v1.16b") VEC("sminp 8b same", "sminp v0.8b,v1.8b,v1.8b") VEC("sminp 8h same", "sminp v0.8h,v1.8h,v1.8h") VEC("sminp 4s same", "sminp v0.4s,v1.4s,v1.4s") VEC("sminp in place", "sminp v0.16b,v1.16b,v0.16b\nfmov x9,d0")
    MEM("prfm", "prfm pldl1keep,[x10,x9]\nprfm pstl2strm,[x10,w9,uxtw #3]")
    return 0;
}
