#!/usr/bin/env python3
"""fpmodes.py SEED [quiet] > fpmodes.c: floating point of vectors and numbers, where ARM and Intel can differ: infinities, NaNs of both kinds,
subnormal numbers, results just above, at and below the least normal size, zeros of both signs; in every rounding mode, with FPCR.FZ and DN,
with FPSR empty or some of its bits set before. One checksum a form and mode (results, FPSR); run.sh compares them with HAO_INTERP=1.
quiet: FPSR is never touched, as in nearly every app. The translator then leaves out checks that only its flags need."""
import random, sys
quiet = len(sys.argv) > 2
r = random.Random(int(sys.argv[1])); forms = []
def add(name, text): forms.append((name, text))
def regs():
    d, n, m = 0, 1, 2; k = r.randrange(6)
    return (d, n, m) if k < 3 else (n, n, m) if k == 3 else (m, n, m) if k == 4 else (d, n, n)
V = ("2s", "4s", "2d")
three = "fadd fsub fmul fdiv fmulx fabd fmla fmls fmax fmin fmaxnm fminnm fcmeq fcmge fcmgt facge facgt frecps frsqrts faddp fmaxp fminp fmaxnmp fminnmp".split()
for T in V:
    for op in three:
        for _ in range(2): d, n, m = regs(); add(op + " " + T, "%s v%d.%s,v%d.%s,v%d.%s" % (op, d, T, n, T, m, T))
    for op in "fsqrt frintn frintm frintp frintz frintx frinti frinta frecpe frsqrte fabs fneg fcvtzs fcvtzu scvtf ucvtf".split(): d, n, _ = regs(); add(op + " " + T, "%s v%d.%s,v%d.%s" % (op, d, T, n, T))
    for op in "fcmeq fcmge fcmgt fcmle fcmlt".split(): d, n, _ = regs(); add(op + " 0 " + T, "%s v%d.%s,v%d.%s,#0.0" % (op, d, T, n, T))
    for op in "fmul fmla fmls fmulx".split(): d, n, m = regs(); k = r.randrange(2 if T == "2d" else 4); add("%s %s[%d]" % (op, T, k), "%s v%d.%s,v%d.%s,v%d.%s[%d]" % (op, d, T, n, T, m, T[-1], k))
for op in "fmaxv fminv fmaxnmv fminnmv".split(): add(op, "%s s0,v1.4s" % op)
for f, T in (("s", "2s"), ("d", "2d")):
    for op in "faddp fmaxp fminp fmaxnmp fminnmp".split(): add("%s %s" % (op, f), "%s %s0,v1.%s" % (op, f, T))
    for op in "fadd fsub fmul fdiv fnmul fmax fmin fmaxnm fminnm fabd fmulx frecps frsqrts fcmeq fcmge fcmgt facge facgt".split(): d, n, m = regs(); add("%s %s" % (op, f), "%s %s%d,%s%d,%s%d" % (op, f, d, f, n, f, m))
    for op in "fmadd fmsub fnmadd fnmsub".split(): d, n, m = regs(); a = r.randrange(4); add("%s %s" % (op, f), "%s %s%d,%s%d,%s%d,%s%d" % (op, f, d, f, n, f, m, f, a))
    for op in "fmul fmla fmls fmulx".split(): d, n, m = regs(); k = r.randrange(4 if f == "s" else 2); add("%s %s[%d]" % (op, f, k), "%s %s%d,%s%d,v%d.%s[%d]" % (op, f, d, f, n, m, f, k))
    for op in "fsqrt frintn frintm frintp frintz frintx frinti frinta fabs fneg frecpe frsqrte".split(): d, n, _ = regs(); add("%s %s" % (op, f), "%s %s%d,%s%d" % (op, f, d, f, n))
    for op in "fcmeq fcmge fcmgt fcmle fcmlt".split(): add("%s 0 %s" % (op, f), "%s %s0,%s1,#0.0" % (op, f, f))
    for op in ("fcmp", "fcmpe"):
        add("%s %s" % (op, f), "%s %s1,%s2\nmrs x9,nzcv\nfmov d0,x9" % (op, f, f)); add("%s 0 %s" % (op, f), "%s %s1,#0.0\nmrs x9,nzcv\nfmov d0,x9" % (op, f))
        for c in ("eq", "ne", "lt", "le", "gt", "ge", "mi", "vs", "hi", "ls"): add("%s b.%s %s" % (op, c, f), "%s %s1,%s2\nb.%s 1f\nfadd %s0,%s0,%s1\n1:" % (op, f, f, c, f, f, f))
    add("fccmp %s" % f, "fcmp %s0,%s1\nfccmp %s1,%s2,#5,gt\nmrs x9,nzcv\nfmov d0,x9" % (f, f, f, f)); add("fcsel %s" % f, "fcmp %s1,%s2\nfcsel %s0,%s2,%s3,ge\nfadd %s0,%s0,%s2" % ((f,) * 8))
    for g in "wx":
        for op in ("fcvtzs", "fcvtzu"): add("%s %s,%s" % (op, g, f), "%s %s9,%s1\nfmov d0,x9" % (op, g, f))
add("fcvt d,s", "fcvt d0,s1"); add("fcvt s,d", "fcvt s0,d1"); add("fcvtl", "fcvtl v0.2d,v1.2s"); add("fcvtl2", "fcvtl2 v0.2d,v1.4s"); add("fcvtn", "fcvtn v0.2s,v1.2d"); add("fcvtn2", "fcvtn2 v0.4s,v1.2d"); add("fcvtxn", "fcvtxn v0.2s,v1.2d")
short = [t for n, t in forms if "\n" not in t]
for k in range(80):              # several in one block: what one leaves in registers is what the next one takes
    pick = [r.choice(short) for _ in range(r.randrange(3, 9))]
    if k % 5 == 4 and not quiet: pick.insert(r.randrange(1, len(pick)), "mrs x9,fpsr\nand x9,x9,#0xffffffffffffff00\nmsr fpsr,x9")
    add("mixed %d" % k, "\n".join(pick))
program = """#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
static uint64_t seed = %d, sum;
static int only = -1, rounds = 500;
static uint64_t rnd(void) { seed ^= seed << 13; seed ^= seed >> 7; seed ^= seed << 17; return seed; }
static void add(const void *p, size_t n) { const uint8_t *b = p; while (n--) { sum ^= *b++; sum *= 1099511628211ull; sum ^= sum >> 29; } }
static uint32_t one(uint32_t like)
{
    static const uint32_t e[] = {0, 0, 0x7f800000, 0x7f800000, 0x7fc00000, 0x7fc01234, 0x7f812345, 1, 0x007fffff, 0x00800000, 0x00800001, 0x00ffffff, 0x01000000, 0x7f7fffff, 0x3f800000, 0x3f7fffff, 0x3f800001, 0x3f000000, 0x40000000, 0x4b000001, 0x4f000000, 0x20000000, 0x1fffffff};
    uint64_t v = rnd();
    uint32_t s = (uint32_t)(v >> 63) << 31;
    switch (v %% 8) {
    case 0: case 1: return s | e[(v >> 8) %% (sizeof e / 4)];
    case 2: return s | ((uint32_t)(v >> 32) & 0x007fffff);                                   /* subnormal */
    case 3: return s | (0x00800000 + ((uint32_t)(v >> 32) & 0x03ffffff));                    /* small */
    case 4: return like ^ s ^ (v >> 8 & 1);                                                  /* to cancel */
    case 5: return s | (0x3f000000 + ((uint32_t)(v >> 32) & 0x01ffffff));
    case 6: return s | (0x1f000000 + ((uint32_t)(v >> 32) & 0x01ffffff));                    /* products near the least normal number */
    default: return (uint32_t)(v >> 32);
    }
}
static uint64_t two(uint64_t like)
{
    static const uint64_t e[] = {0, 0, 0x7ff0000000000000, 0x7ff0000000000000, 0x7ff8000000000000, 0x7ff8000000001234, 0x7ff0000012345678, 1, 0x000fffffffffffff, 0x0010000000000000, 0x0010000000000001, 0x001fffffffffffff, 0x7fefffffffffffff, 0x3ff0000000000000, 0x3fefffffffffffff, 0x3ff0000000000001, 0x3fe0000000000000, 0x4000000000000000, 0x2000000000000000, 0x1fffffffffffffff, 0x3810000000000000, 0x380fffffffffffff, 0x36a0000000000000, 0x47efffffffffffff};
    uint64_t v = rnd(), w = rnd(), s = v & 1ull << 63;
    switch (v %% 8) {
    case 0: case 1: return s | e[(v >> 8) %% (sizeof e / 8)];
    case 2: return s | (w & 0x000fffffffffffff);
    case 3: return s | (0x0010000000000000 + (w & 0x007fffffffffffff));
    case 4: return like ^ s ^ (v >> 8 & 1);
    case 5: return s | (0x3fe0000000000000 + (w & 0x003fffffffffffff));
    case 6: return s | (0x1fe0000000000000 + (w & 0x003fffffffffffff));
    default: return w & 1 ? w : s | (0x3800000000000000 + (w & 0x001fffffffffffff));
    }
}
static void fill(uint32_t *v, int n) { for (int k = 0; k < n; k++) v[k] = one(k > 3 ? v[k - 4] : 0); }
static void fill2(uint64_t *v, int n) { for (int k = 0; k < n; k++) v[k] = two(k > 1 ? v[k - 2] : 0); }
static const uint64_t modes[] = {0, 1ull << 24, 1ull << 25, 1ull << 22, 2ull << 22, 3ull << 22, 3ull << 24, 1ull << 24 | 3ull << 22, 1ull << 24 | 2ull << 22};
static const uint64_t before[] = {0, 0x10, 0x80, 0x90, 0x9f, 0x18};
static int number;
#define FORM(name, text) for (int m = 0; m < 9; m++, number++) { if (only >= 0 && only != number) continue; seed = 0x1234567 + number * 0x9E3779B97F4A7C15ull; sum = 14695981039346656037ull; for (int k = 0; k < rounds; k++) { \\
    union { uint64_t d[12]; uint32_t s[24]; } v; memset(&v, 0, sizeof v); if (rnd() & 1 || strstr(name, "4s") || strstr(name, "2s")) fill(v.s, 16); else fill2(v.d, 8); \\
    uint64_t mode = modes[m], pre = before[rnd() %% 6], save, in[8]; memcpy(in, &v, 64); \\
    __asm__ volatile("mrs %%0,fpcr\\nldp q0,q1,[%%1]\\nldp q2,q3,[%%1,#32]\\nmsr fpcr,%%2\\nmsr fpsr,%%3\\n" text "\\nstp q0,q1,[%%1]\\nstp q2,q3,[%%1,#32]\\nmrs x9,fpsr\\nmsr fpcr,%%0\\nstr x9,[%%1,#64]" : "=&r"(save) : "r"(&v), "r"(mode), "r"(pre) : "x9", "v0", "v1", "v2", "v3", "cc", "memory"); \\
    add(&v, 72); if (only >= 0) printf("%%d %%016llx %%016llx %%016llx %%016llx %%016llx %%016llx %%016llx %%016llx pre %%llx -> %%016llx %%016llx %%016llx %%016llx %%016llx %%016llx %%016llx %%016llx fpsr %%llx\\n", k, in[0], in[1], in[2], in[3], in[4], in[5], in[6], in[7], pre, v.d[0], v.d[1], v.d[2], v.d[3], v.d[4], v.d[5], v.d[6], v.d[7], v.d[8]); } \\
    printf("%%-5d %%-20s mode %%d %%016llx\\n", number, name, m, sum); }""" % (r.getrandbits(62) | 1)
if quiet: program = program.replace("\\nmsr fpsr,%3", "").replace("mrs x9,fpsr", "mov x9,#0")
print(program)
step = 20
for k in range(0, len(forms), step): print("__attribute__((noinline)) static void part%d(void)\n{" % (k // step)); [print('    FORM("%s", "%s")' % (n, t.replace("\n", "\\n"))) for n, t in forms[k:k + step]]; print("}")
print("int main(int c, char **v) { if (c > 1) only = atoi(v[1]); if (c > 2) rounds = atoi(v[2]); %s return 0; }" % " ".join("part%d();" % (k // step) for k in range(0, len(forms), step)))
