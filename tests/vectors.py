#!/usr/bin/env python3
"""vectors.py SEED > vectors.c: vector instructions in every lane size, with random and with extreme operands, with registers used twice,
alone and among scalar floating point. The program prints one checksum a form (results and FPSR); run.sh compares them with HAO_INTERP=1."""
import random, sys
r = random.Random(int(sys.argv[1])); forms = []
def add(name, text): forms.append((name, text))
def regs():                      # destination, first, second: mostly different, sometimes the same
    d, n, m = 0, 1, 2; k = r.randrange(6)
    return (d, n, m) if k < 3 else (n, n, m) if k == 3 else (m, n, m) if k == 4 else (d, n, n)
for T in ("8b", "16b", "4h", "8h", "2s", "4s"):
    for op in ("shadd", "uhadd", "srhadd", "urhadd", "shsub", "uhsub", "sshl", "ushl", "srshl", "urshl", "sqshl", "uqshl", "sqrshl", "uqrshl", "smaxp", "umaxp", "sminp", "uminp", "addp", "mul", "mla", "mls"):
        d, n, m = regs(); add(op + " " + T, "%s v%d.%s,v%d.%s,v%d.%s" % (op, d, T, n, T, m, T))
    if T[-1] != "s": d, n, _ = regs(); add("usqadd " + T, "usqadd v%d.%s,v%d.%s" % (d, T, n, T))
    if T[-1] != "b":
        for op in ("sqshl", "uqshl", "sqshlu"):
            for k in sorted(r.sample(range(16 if T[-1] == "h" else 32), 3)): d, n, _ = regs(); add("%s %s #%d" % (op, T, k), "%s v%d.%s,v%d.%s,#%d" % (op, d, T, n, T, k))
for n in (2, 3, 4):              # one lane of several registers, and one element in all lanes; with the address moved on
    vs = lambda s: "{" + ",".join("v%d.%s" % (k, s) for k in range(n)) + "}"
    for s, e in (("b", 16), ("h", 8), ("s", 4), ("d", 2)):
        k = r.randrange(e); size = 16 // e
        add("ld%d %s[%d]" % (n, s, k), "mov x9,%%1\nld%d %s[%d],[x9]" % (n, vs(s), k)); add("st%d %s[%d]" % (n, s, k), "add x9,%%1,#8\nst%d %s[%d],[x9],#%d\nldr q1,[%%1]\nsub x9,x9,%%1\nfmov d0,x9" % (n, vs(s), k, n * size))
        add("ld%d %s[%d] post" % (n, s, k), "add x9,%%1,#8\nmov x10,#24\nld%d %s[%d],[x9],x10\nsub x9,x9,%%1\nfmov d0,x9" % (n, vs(s), k))
        for T in ("%d%s" % (e, s),) + (("%d%s" % (e // 2, s),) if s != "d" else ("1d",)): add("ld%dr %s" % (n, T), "mov x9,%%1\nld%dr %s,[x9],#%d\nsub x9,x9,%%1\nmov v2.d[1],x9" % (n, vs(T), n * size))
add("fmov to d[1]", "fmov x9,d1\nadd x9,x9,#1\nfmov v0.d[1],x9"); add("fmov from d[1]", "fmov x9,v1.d[1]\nadd x9,x9,#1\nfmov d0,x9")
for T in ("2d",):
    for op in ("sshl", "ushl", "srshl", "urshl", "add", "cmgt"): d, n, m = regs(); add(op + " 2d", "%s v%d.2d,v%d.2d,v%d.2d" % (op, d, n, m))
for op in ("smull", "smlal", "smlsl", "umull", "umlal", "umlsl", "sqdmull", "sqdmlal"):
    for half in ("", "2"):
        for w, s, lanes in (("4s", "8h" if half else "4h", 8), ("2d", "4s" if half else "2s", 4)):
            for k in sorted(r.sample(range(lanes), 3)): d, n, m = regs(); add("%s%s %s[%d]" % (op, half, w, k), "%s%s v%d.%s,v%d.%s,v%d.%s[%d]" % (op, half, d, w, n, s, m, s[-1], k))
for T in ("2s", "4s", "2d"):
    for op in ("fmax", "fmin", "fmaxnm", "fminnm"): d, n, m = regs(); add("%s %s" % (op, T), "%s v%d.%s,v%d.%s,v%d.%s" % (op, d, T, n, T, m, T))
for T, bits in (("2s", 32), ("4s", 32), ("2d", 64)):
    for op in ("scvtf", "ucvtf", "fcvtzs", "fcvtzu"):
        for k in sorted(r.sample(range(1, bits + 1), 3)) + [bits]: d, n, _ = regs(); add("%s %s #%d" % (op, T, k), "%s v%d.%s,v%d.%s,#%d" % (op, d, T, n, T, k))
for g, bits in (("w", 32), ("x", 64)):
    for f in "sd":
        for op in ("scvtf", "ucvtf"):
            for k in sorted(r.sample(range(1, bits + 1), 3)) + [bits]: add("%s %s,%s #%d" % (op, f, g, k), "fmov x9,d1\n%s %s0,%s9,#%d" % (op, f, g, k)); add("%s %s,%s #%d used" % (op, f, g, k), "fmov x9,d1\n%s %s3,%s9,#%d\nfmul %s3,%s3,%s3\nfadd %s0,%s3,%s2" % ((op, f, g, k) + (f,) * 6))
        for op in ("fcvtzs", "fcvtzu"):
            for k in sorted(r.sample(range(1, bits + 1), 3)) + [bits]: add("%s %s,%s #%d" % (op, g, f, k), "%s %s9,%s1,#%d\nfmov d0,x9" % (op, g, f, k)); add("%s %s,%s #%d small" % (op, g, f, k), "fmov x9,d1\nscvtf %s3,w9,#30\nfmul %s3,%s3,%s3\n%s %s9,%s3,#%d\nfmov d0,x9" % (f, f, f, f, op, g, f, k))
for op, g in (("crc32b", "w"), ("crc32h", "w"), ("crc32w", "w"), ("crc32x", "x"), ("crc32cx", "x")): add(op, "fmov x9,d1\nfmov x10,d2\n%s w9,w9,%s10\nfmov d0,x9" % (op, g)); add(op + " same", "fmov x9,d1\n%s w9,w9,%s9\nfmov d0,x9" % (op, g))
print("""#include <stdint.h>
#include <stdio.h>
#include <string.h>
static uint64_t seed = %d, sum;
static uint64_t rnd(void) { seed ^= seed << 13; seed ^= seed >> 7; seed ^= seed << 17; return seed; }
static void add(const void *p, size_t n) { const uint8_t *b = p; while (n--) { sum ^= *b++; sum *= 1099511628211ull; sum ^= sum >> 29; } }
/* lanes at the ends of their ranges, small counts for shifts, floating point numbers of every size, and noise */
static uint64_t word(void)
{
    static const uint64_t ends[] = {0, ~0ull, 0x8000800080008000ull, 0x7fff7fff7fff7fffull, 0x8080808080808080ull, 0x7f7f7f7f7f7f7f7full, 0x8000000080000000ull, 0x7fffffff7fffffffull,
        1ull << 63, ~0ull >> 1, 0x0001000100010001ull, 0x7ff0000000000000ull, 0x7f8000007f800000ull, 0x7fc000007fc00000ull, 0x7ff8000000000000ull, 0x0000000100000001ull, 0x3ff0000000000000ull, 0x3f8000003f800000ull, 0xbf800000bf800000ull};
    uint64_t v = rnd();
    switch (rnd() %% 8) {
    case 0: return ends[v %% (sizeof ends / 8)];
    case 1: return ends[v %% (sizeof ends / 8)] ^ (rnd() & rnd() & rnd() & rnd());
    case 2: { uint8_t b[8]; for (int k = 0; k < 8; k++) b[k] = (uint8_t)((int)(rnd() %% 70) - 35); memcpy(&v, b, 8); return v; }
    case 3: { float f[2] = {(float)((int64_t)rnd() >> (rnd() %% 64)), (float)((int64_t)rnd() >> (rnd() %% 64)) / 65536}; memcpy(&v, f, 8); return v; }
    case 4: { double d = (double)((int64_t)rnd() >> (rnd() %% 64)) / (double)(1ull << (rnd() %% 63)); memcpy(&v, &d, 8); return v; }
    default: return v;
    }
}
#define FORM(name, text) { sum = 14695981039346656037ull; for (int k = 0; k < 3000; k++) { uint64_t v[10] = {word(), word(), word(), word(), word(), word(), 0, 0, word(), word()}, c = rnd(), y; \\
    if (rnd() %% 4 == 0) v[4] = v[2], v[5] = v[3]; \\
    __asm__ volatile("msr fpsr,xzr\\nldp q0,q1,[%%1]\\nldr q2,[%%1,#32]\\nldr q3,[%%1,#64]\\ncmp %%2,#0\\n" text "\\ncset %%w0,lt\\nstp q0,q1,[%%1]\\nstr q2,[%%1,#32]\\nstr q3,[%%1,#64]\\nmrs x9,fpsr\\nstr x9,[%%1,#48]" : "=&r"(y) : "r"(v), "r"(c) : "x9", "x10", "v0", "v1", "v2", "v3", "v4", "cc", "memory"); \\
    add(v, 80); add(&y, 8); } printf("%%-22s %%016llx\\n", name, sum); }""" % (r.getrandbits(62) | 1))
step = 40
for k in range(0, len(forms), step): print("__attribute__((noinline)) static void part%d(void)\n{" % (k // step)); [print('    FORM("%s", "%s")' % (n, t.replace("\n", "\\n"))) for n, t in forms[k:k + step]]; print("}")
print("int main(void) { %s return 0; }" % " ".join("part%d();" % (k // step) for k in range(0, len(forms), step)))
