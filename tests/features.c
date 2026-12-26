/* The ARM features a converted program is told about (hw.optional.arm.FEAT_...): each instruction must run and give the
 * right result, and a feature that is not announced must not be needed. `features` prints one line for each; the
 * expected values are computed in plain C. A feature in the list that is not announced, or fails, counts as wrong. */
#include <arm_acle.h>
#include <arm_neon.h>
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <sys/sysctl.h>
#include <sys/wait.h>
#include <unistd.h>

static uint32_t ror(uint32_t x, int n) { return x >> n | x << (32 - n); }
static uint64_t ror64(uint64_t x, int n) { return n ? x >> n | x << (64 - n) : x; }
static volatile uint8_t seed = 7;
static void bytes(void *p, int n, unsigned k) { for (int i = 0; i < n; i++) ((uint8_t *)p)[i] = (uint8_t)((i + 3) * k * seed + (i << 5)); }

static int dotprod(void)
{
    uint8_t a[16], b[16]; bytes(a, 16, 11); bytes(b, 16, 23);
    uint32x4_t r = vdotq_u32(vdupq_n_u32(9), vld1q_u8(a), vld1q_u8(b)), l = vdotq_laneq_u32(vdupq_n_u32(9), vld1q_u8(a), vld1q_u8(b), 2);
    int32x4_t s = vdotq_s32(vdupq_n_s32(-4), vreinterpretq_s8_u8(vld1q_u8(a)), vreinterpretq_s8_u8(vld1q_u8(b)));
    for (int i = 0; i < 4; i++) {
        uint32_t u = 9, e = 9; int32_t g = -4;
        for (int k = 0; k < 4; k++) { u += a[4*i+k] * b[4*i+k]; e += a[4*i+k] * b[8+k]; g += (int8_t)a[4*i+k] * (int8_t)b[4*i+k]; }
        if (r[i] != u || l[i] != e || s[i] != g) return 0;
    }
    return 1;
}
static int fp16(void)
{
    float16x8_t a = {1, 2, 3, 4, -5, 0.5, 7, 1000}, b = vdupq_n_f16(1.5f), r = vfmaq_f16(a, a, b), q = vsqrtq_f16(vabsq_f16(a));
    volatile __fp16 x = 3; _Float16 h = (_Float16)x * (_Float16)0.25;
    for (int i = 0; i < 8; i++) if ((float)r[i] != (float)a[i] * 2.5f || fabsf((float)q[i] - sqrtf(fabsf((float)a[i]))) > 0.02f) return 0;
    return (float)h == 0.75f;
}
static int fhm(void)
{
    float16x8_t a = {1, 2, 3, 4, 5, 6, 7, 8}, b = {2, 3, 4, 5, 6, 7, 8, 9};
    float32x4_t l = vfmlalq_low_f16(vdupq_n_f32(1), a, b), h = vfmlslq_high_f16(vdupq_n_f32(1), a, b);
    for (int i = 0; i < 4; i++) if (l[i] != 1 + (float)a[i] * (float)b[i] || h[i] != 1 - (float)a[i+4] * (float)b[i+4]) return 0;
    return 1;
}
static int sha3(void)
{
    uint64x2_t a, b, c; bytes(&a, 16, 3); bytes(&b, 16, 5); bytes(&c, 16, 13);
    uint64x2_t e = veor3q_u64(a, b, c), r = vrax1q_u64(a, b), x = vxarq_u64(a, b, 19), n = vbcaxq_u64(a, b, c);
    for (int i = 0; i < 2; i++) if (e[i] != (a[i] ^ b[i] ^ c[i]) || r[i] != (a[i] ^ ror64(b[i], 63)) || x[i] != ror64(a[i] ^ b[i], 19) || n[i] != (a[i] ^ (b[i] & ~c[i]))) return 0;
    return 1;
}
static int rdm(void)
{
    int16x8_t a, b, c; bytes(&a, 16, 3); bytes(&b, 16, 5); bytes(&c, 16, 13);
    int16x8_t p = vqrdmlahq_s16(a, b, c), m = vqrdmlshq_s16(a, b, c);
    for (int i = 0; i < 8; i++) {
        int64_t x = ((int64_t)a[i] * 32768 * 2 + 2 * (int64_t)b[i] * c[i] + 32768) >> 16, y = ((int64_t)a[i] * 32768 * 2 - 2 * (int64_t)b[i] * c[i] + 32768) >> 16;
        x = x > 32767 ? 32767 : x < -32768 ? -32768 : x; y = y > 32767 ? 32767 : y < -32768 ? -32768 : y;
        if (p[i] != x || m[i] != y) return 0;
    }
    return 1;
}
static int lse(void)
{
    uint64_t m = 40, o, c = 42; __uint128_t w = 5;
    __asm__ volatile("ldaddal %2, %0, %1" : "=r"(o), "+Q"(m) : "r"(2ull)); if (o != 40 || m != 42) return 0;
    __asm__ volatile("casal %0, %2, %1" : "+r"(c), "+Q"(m) : "r"(7ull)); if (c != 42 || m != 7) return 0;
    __asm__ volatile("swpal %2, %0, %1" : "=r"(o), "+Q"(m) : "r"(8ull)); if (o != 7 || m != 8) return 0;
    register uint64_t x0 __asm__("x0") = 5, x1 __asm__("x1") = 0, x2 __asm__("x2") = 6, x3 __asm__("x3") = 9;
    __asm__ volatile("caspal x0, x1, x2, x3, %2" : "+r"(x0), "+r"(x1), "+Q"(w) : "r"(x2), "r"(x3));
    return w == ((__uint128_t)9 << 64 | 6);
}
static int sha1(void) { uint32x4_t a, b; bytes(&a, 16, 3); bytes(&b, 16, 7); uint32x4_t r = vsha1su0q_u32(a, b, a);
    return vsha1h_u32(0x80000003) == ror(0x80000003, 2) && r[0] == (a[0] ^ a[2] ^ a[0]) && r[2] == (a[2] ^ b[0] ^ a[2]); }
static int sha256(void)
{
    uint32x4_t a, b; bytes(&a, 16, 3); bytes(&b, 16, 7); uint32x4_t r = vsha256su0q_u32(a, b);
    for (int i = 0; i < 4; i++) { uint32_t w = i < 3 ? a[i+1] : b[0]; if (r[i] != a[i] + (ror(w, 7) ^ ror(w, 18) ^ w >> 3)) return 0; }
    return 1;
}
static int sha512(void)
{
    uint64x2_t a, b; bytes(&a, 16, 3); bytes(&b, 16, 7); uint64x2_t r = vsha512su0q_u64(a, b);
    for (int i = 0; i < 2; i++) { uint64_t w = i ? b[0] : a[1]; if (r[i] != a[i] + (ror64(w, 1) ^ ror64(w, 8) ^ w >> 7)) return 0; }
    return 1;
}
static int aes(void) { uint8x16_t z = vdupq_n_u8(0), e = vaeseq_u8(z, z), d = vaesdq_u8(e, z), m = vaesimcq_u8(vaesmcq_u8(e));
    for (int i = 0; i < 16; i++) if (e[i] != 0x63 || d[i] || m[i] != 0x63) return 0; return 1; }
static int pmull(void) { __uint128_t r = (__uint128_t)vmull_p64(0x8000000000000003ull, 3); return (uint64_t)r == 0x8000000000000005ull && (uint64_t)(r >> 64) == 1; }
static int crc32(void) { uint32_t c = ~0u, k = ~0u; const char *s = "123456789"; for (int i = 0; i < 9; i++) { c = __crc32b(c, s[i]); k = __crc32cb(k, s[i]); } return ~c == 0xcbf43926 && ~k == 0xe3069283; }
static int frintts(void) { double r, q; __asm__("frint32z %d0, %d1" : "=w"(r) : "w"(-7.9)); __asm__("frint64x %d0, %d1" : "=w"(q) : "w"(1e30)); return r == -7 && q == -9223372036854775808.0; }
static int lrcpc(void) { uint64_t m = 5, o; __asm__ volatile("ldapr %0, %1" : "=r"(o) : "Q"(m)); return o == 5; }
static int lrcpc2(void) { uint64_t m[2] = {5, 6}, o; __asm__ volatile("ldapur %0, [%1, #8]\n stlur %0, [%1]" : "=&r"(o) : "r"(m) : "memory"); return o == 6 && m[0] == 6; }
static int fcma(void)
{
    float32x4_t a = {1, 2, 3, 4}, b = {5, 6, 7, 8}, r = vcaddq_rot90_f32(a, b), m = vcmlaq_rot90_f32(vcmlaq_f32(vdupq_n_f32(0), a, b), a, b);
    return r[0] == 1 - 6 && r[1] == 2 + 5 && r[2] == 3 - 8 && r[3] == 4 + 7 && m[0] == 1*5 - 2*6 && m[1] == 1*6 + 2*5 && m[2] == 3*7 - 4*8 && m[3] == 3*8 + 4*7;
}
static int jscvt(void) { int32_t r; __asm__("fjcvtzs %w0, %d1" : "=r"(r) : "w"(4294967301.75) : "cc"); return r == 5; }
#define NZCV(v) __asm__ volatile("mrs %0, nzcv" : "=r"(v))
static int flagm(void)
{
    uint64_t f, g;
    __asm__ volatile("cmp xzr, xzr\n cfinv\n mrs %0, nzcv\n rmif %2, #4, #15\n mrs %1, nzcv" : "=&r"(f), "=r"(g) : "r"(0xA0ull) : "cc");
    if (f >> 28 != 4 || g >> 28 != 10) return 0;
    __asm__ volatile("cmp xzr, xzr\n setf8 %w1\n mrs %0, nzcv" : "=r"(f) : "r"(0x80) : "cc");
    return f >> 28 == 11;   /* N, V; C stays */
}
static int flagm2(void) { uint64_t f, g; __asm__ volatile("fcmp %d2, %d2\n axflag\n mrs %0, nzcv\n xaflag\n mrs %1, nzcv" : "=&r"(f), "=r"(g) : "w"((double)NAN) : "cc"); return f >> 28 == 4 && g >> 28 == 3; }
static int dpb(void) { uint64_t m = 5; __asm__ volatile("dc cvap, %0" : : "r"(&m) : "memory"); return m == 5; }
static int dpb2(void) { uint64_t m = 5; __asm__ volatile("dc cvadp, %0" : : "r"(&m) : "memory"); return m == 5; }
static int sb(void) { __asm__ volatile("sb"); return 1; }

static const struct { const char *name; int (*run)(void); } all[] = {
    {"hw.optional.arm.FEAT_DotProd", dotprod}, {"hw.optional.arm.FEAT_FP16", fp16}, {"hw.optional.arm.FEAT_FHM", fhm},
    {"hw.optional.arm.FEAT_SHA3", sha3}, {"hw.optional.arm.FEAT_RDM", rdm}, {"hw.optional.arm.FEAT_LSE", lse},
    {"hw.optional.arm.FEAT_SHA1", sha1}, {"hw.optional.arm.FEAT_SHA256", sha256}, {"hw.optional.arm.FEAT_SHA512", sha512},
    {"hw.optional.arm.FEAT_AES", aes}, {"hw.optional.arm.FEAT_PMULL", pmull}, {"hw.optional.arm.FEAT_CRC32", crc32},
    {"hw.optional.arm.FEAT_FRINTTS", frintts}, {"hw.optional.arm.FEAT_LRCPC", lrcpc}, {"hw.optional.arm.FEAT_LRCPC2", lrcpc2},
    {"hw.optional.arm.FEAT_FCMA", fcma}, {"hw.optional.arm.FEAT_JSCVT", jscvt}, {"hw.optional.arm.FEAT_FlagM", flagm},
    {"hw.optional.arm.FEAT_FlagM2", flagm2}, {"hw.optional.arm.FEAT_DPB", dpb}, {"hw.optional.arm.FEAT_DPB2", dpb2},
    {"hw.optional.arm.FEAT_SB", sb},
    /* the older names of some */
    {"hw.optional.AdvSIMD", dotprod}, {"hw.optional.armv8_crc32", crc32}, {"hw.optional.armv8_1_atomics", lse},
    {"hw.optional.armv8_2_fhm", fhm}, {"hw.optional.armv8_2_sha512", sha512}, {"hw.optional.armv8_2_sha3", sha3},
    {"hw.optional.armv8_3_compnum", fcma}, {"hw.optional.neon_fp16", fp16},
};

int main(void)
{
    int wrong = 0, n = (int)(sizeof all / sizeof *all);
    for (int i = 0; i < n; i++) {
        int told = 0, st = 0; size_t z = sizeof told;
        if (sysctlbyname(all[i].name, &told, &z, NULL, 0)) told = -1;
        fflush(stdout);
        pid_t p = fork();
        if (!p) _exit(all[i].run() ? 0 : 1);
        waitpid(p, &st, 0);
        const char *r = WIFSIGNALED(st) ? "stopped" : WEXITSTATUS(st) ? "wrong result" : "right";
        if (told != 1 || st) wrong++, printf("%s told %d: %s\n", all[i].name, told, r);
    }
    printf("features %d wrong %d\n", n, wrong);
    return wrong != 0;
}
