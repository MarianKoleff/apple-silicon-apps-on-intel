#!/usr/bin/env python3
"""chains.py SEED [N] > chains.c: N blocks of 6 to 40 instructions in a row on the same few vector registers: integer and floating point, vector
and scalar, loads and stores of whole registers and of parts, moves, constants, compares with branches. The translator keeps values in processor
registers from one instruction to the next and leaves out loads (x86_emit.c, xren); what a chain leaves must be what the interpreter computes.
Every block runs with many different operands and prints one checksum (all registers, memory, flags, FPSR)."""
import random, sys
r = random.Random(int(sys.argv[1])); count = int(sys.argv[2]) if len(sys.argv) > 2 else 300; R = 10
v = lambda: r.randrange(R)
ints = ["8b", "16b", "4h", "8h", "2s", "4s"]
def one():
    k = r.randrange(30); d, n, m = v(), v(), v(); T = r.choice(ints); F = r.choice(["2s", "4s", "2d", "4s"]); f = r.choice("sd"); off = 16 * r.randrange(6); S, W = r.choice([("8b", "8h"), ("4h", "4s"), ("2s", "2d")]); S2 = {"8b": "16b", "4h": "8h", "2s": "4s"}[S]
    if k < 4: return "%s v%d.%s,v%d.%s,v%d.%s" % (r.choice(["add", "sub", "mul", "mla", "mls", "smax", "umin", "cmgt", "cmeq", "cmhi", "sqadd", "uqsub", "shadd", "sshl", "addp", "zip1", "zip2", "uzp1", "trn2", "smaxp"]), d, T, n, T, m, T)
    if k < 6: q = r.choice(["8b", "16b"]); return "%s v%d.%s,v%d.%s,v%d.%s" % (r.choice(["and", "orr", "eor", "bic", "orn", "bsl", "bit", "bif", "cmtst"]), d, q, n, q, m, q)
    if k < 9: return "%s v%d.%s,v%d.%s,v%d.%s" % (r.choice(["fadd", "fsub", "fmul", "fmla", "fmls", "fmla", "fmax", "fminnm", "fcmgt", "fcmeq", "fabd"]), d, F, n, F, m, F)
    if k == 9: return "%s v%d.4s,v%d.4s,v%d.s[%d]" % (r.choice(["fmla", "fmul", "mla"]), d, n, m, r.randrange(4))
    if k < 13: return "%s %s%d,%s%d,%s%d" % (r.choice(["fadd", "fsub", "fmul", "fdiv", "fnmul"]), f, d, f, n, f, m)
    if k == 13: return r.choice(["fmadd %s%d,%s%d,%s%d,%s%d", "fmsub %s%d,%s%d,%s%d,%s%d"]) % (f, d, f, n, f, m, f, v())
    if k == 14: return "%s %s%d,%s%d" % (r.choice(["fmov", "fneg", "fabs", "fsqrt"]), f, d, f, n)
    if k == 15: return "mov v%d.16b,v%d.16b" % (d, n)
    if k == 16: return r.choice(["movi v%d.4s,#%d", "movi v%d.8h,#%d", "movi v%d.16b,#%d"]) % (d, r.randrange(256))
    if k == 17: return "ldr q%d,[%%1,#%d]" % (d, off)
    if k == 18: return "str q%d,[%%1,#%d]" % (d, off)
    if k == 19: return "%s %s%d,[%%1,#%d]" % (r.choice(["ldr", "str"]), f, d, off)
    if k == 20: return r.choice(["mov v%d.s[%d],w9" % (d, r.randrange(4)), "mov v%d.d[1],v%d.d[0]" % (d, n), "umov w9,v%d.h[%d]" % (d, r.randrange(8)), "ins v%d.b[%d],v%d.b[3]" % (d, r.randrange(16), n), "fmov x9,d%d" % n, "fmov d%d,x9" % d, "dup v%d.4s,w9" % d, "dup v%d.4s,v%d.s[%d]" % (d, n, r.randrange(4))])
    if k == 21: return "%s v%d.%s,v%d.%s,v%d.%s" % (r.choice(["smull", "umlal", "saddl", "uabdl"]), d, W, n, S, m, S)
    if k == 22: return "%s2 v%d.%s,v%d.%s,v%d.%s" % (r.choice(["smull", "umlal", "saddl", "uabdl"]), d, W, n, S2, m, S2)
    if k == 23: return "%s v%d.%s,v%d.%s,#%d" % (r.choice(["ushll", "sshll"]), d, W, n, S, r.randrange(7)) if r.randrange(2) else "%s v%d.%s,v%d.%s,#%d" % (r.choice(["sqshrn", "shrn", "sqrshrun"]), d, S, n, W, 1 + r.randrange(7))
    if k == 24: return "%s v%d.%s,v%d.%s,#%d" % (r.choice(["shl", "sshr", "ushr", "usra", "sri", "sli", "srshr"]), d, T, n, T, 1 + r.randrange(6))
    if k == 25: return "tbl v%d.16b,{v%d.16b},v%d.16b" % (d, n, m) if r.randrange(2) else "ext v%d.16b,v%d.16b,v%d.16b,#%d" % (d, n, m, r.randrange(16))
    if k == 26: return r.choice(["scvtf v%d.4s,v%d.4s", "fcvtzs v%d.4s,v%d.4s", "frintm v%d.4s,v%d.4s", "fneg v%d.4s,v%d.4s", "fcvtl v%d.2d,v%d.2s", "fcvtn v%d.2s,v%d.2d", "rev64 v%d.4s,v%d.4s", "xtn v%d.4h,v%d.4s", "abs v%d.8h,v%d.8h", "cnt v%d.16b,v%d.16b"]) % (d, n)
    if k == 27: return "scvtf %s%d,w9" % (f, d) if r.randrange(2) else "fcvtzs w9,%s%d" % (f, n)
    if k == 28: return r.choice(["%s v%d.8h,v%d.8h,v%d.8h" % (r.choice(["fadd", "fmul", "fmla"]), d, n, m), "fmla v%d.8h,v%d.8h,v%d.h[%d]" % (d, n, r.randrange(R), r.randrange(8)), "fcvtl v%d.4s,v%d.4h" % (d, n), "fcvtn v%d.4h,v%d.4s" % (d, n)])
    q = v(); q = q if q < R - 1 else 0
    return r.choice(["ld1 {v%d.16b,v%d.16b},[%%1]" % (q, q + 1), "ld2 {v%d.8h,v%d.8h},[%%1]" % (q, q + 1), "st2 {v%d.4s,v%d.4s},[%%1]" % (q, q + 1), "ld1 {v%d.s}[%d],[%%1]" % (d, r.randrange(4)), "ld1r {v%d.4s},[%%1]" % d])
def chain(k):
    out = []
    for _ in range(r.randrange(6, 41)):
        if r.randrange(12) == 0: out += ["%s %s%d,%s%d" % ((r.choice(["fcmp", "fcmpe"]),) + (lambda f: (f, v(), f, v()))(r.choice("sd"))), "%s 1f" % r.choice(["b.lt", "b.eq", "b.gt", "b.vs", "b.ge", "b.ne"])] if r.randrange(2) else ["cmp x9,#%d" % r.randrange(9), "b.%s 1f" % r.choice(["lo", "eq"])]
        out.append(one())
    if r.randrange(3) == 0: out = ["mov x10,#%d" % r.randrange(2, 6), "2:"] + out + ["subs x10,x10,#1", "b.ne 2b"]
    return "\\n".join(out + ["1:"])
print("""#include <stdint.h>
#include <stdio.h>
#include <string.h>
static uint64_t seed = %d;
static uint64_t rnd(void) { seed ^= seed << 13; seed ^= seed >> 7; seed ^= seed << 17; return seed; }
static uint64_t word(int how)      /* mostly ordinary numbers: chains of noise soon hold nothing but NaNs */
{
    uint64_t v = rnd();
    float f[2]; double d;
    switch (how) {
    case 0: f[0] = (float)((int)(v %% 2001) - 1000) / 8; f[1] = (float)((int)(v >> 32 & 4095) - 2048) / 64; memcpy(&v, f, 8); return v;
    case 1: d = (double)((int)(v %% 200001) - 100000) / 256; memcpy(&v, &d, 8); return v;
    case 2: return v & 0x00ff00ff00ff00ffull;
    case 3: return v %% 7 ? v & 0x0f0f0f0f0f0f0f0full : 0;
    default: return v;
    }
}
typedef void block(uint64_t *mem, uint64_t *regs);
#define LOAD "ldp q0,q1,[%%0]\\nldp q2,q3,[%%0,#32]\\nldp q4,q5,[%%0,#64]\\nldp q6,q7,[%%0,#96]\\nldp q8,q9,[%%0,#128]\\nldr x9,[%%0,#160]\\nmsr fpsr,xzr\\n"
#define STORE "\\nmrs x10,nzcv\\nstp q0,q1,[%%0]\\nstp q2,q3,[%%0,#32]\\nstp q4,q5,[%%0,#64]\\nstp q6,q7,[%%0,#96]\\nstp q8,q9,[%%0,#128]\\nstr x9,[%%0,#160]\\nstr x10,[%%0,#168]\\nmrs x10,fpsr\\nstr x10,[%%0,#176]"
#define CHAIN(n, text) __attribute__((noinline)) static void n(uint64_t *mem, uint64_t *regs) { __asm__ volatile(LOAD text STORE : : "r"(regs), "r"(mem) : "x9", "x10", "v0", "v1", "v2", "v3", "v4", "v5", "v6", "v7", "v8", "v9", "cc", "memory"); }""" % (r.getrandbits(62) | 1))
for k in range(count): print('CHAIN(c%d, "%s")' % (k, chain(k)))
print("static block *const all[] = {%s};" % ",".join("c%d" % k for k in range(count)))
print("""int main(void)
{
    for (unsigned n = 0; n < sizeof all / sizeof *all; n++) {
        uint64_t sum = 14695981039346656037ull;
        for (int k = 0; k < 400; k++) {
            uint64_t regs[24] = {0}, mem[16];
            int how = (int)(rnd() % 6);
            for (int q = 0; q < 21; q++) regs[q] = word(how == 5 ? (int)(rnd() % 5) : how);
            for (int q = 0; q < 16; q++) mem[q] = word(how == 5 ? (int)(rnd() % 5) : how);
            all[n](mem, regs);
            for (int q = 0; q < 24; q++) sum = (sum ^ regs[q]) * 1099511628211ull, sum ^= sum >> 31;
            for (int q = 0; q < 16; q++) sum = (sum ^ mem[q]) * 1099511628211ull, sum ^= sum >> 31;
        }
        printf("c%u %016llx\\n", n, sum); fflush(stdout);
    }
    return 0;
}""")
