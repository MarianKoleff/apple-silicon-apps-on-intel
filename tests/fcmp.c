/* Every condition behind a floating point comparison, as a branch forward and as the end of a loop, for all pairs of awkward
 * numbers: the translator branches on the flags of UCOMIS (jit_fp.inc). Compare the output with HAO_INTERP=1. */
#include <stdio.h>
#include <math.h>
#include <stdint.h>
#include <string.h>
/* each condition of a branch behind FCMP, forward and as a loop, all pairs of values */
static double D[] = {0, -0.0, 1, -1, 2.5, 1e300, -1e300, 5e-324, INFINITY, -INFINITY, NAN, 1e-310};
static float F[] = {0, -0.0f, 1, -1, 2.5f, 1e38f, -1e38f, 1e-45f, INFINITY, -INFINITY, NAN, 1e-40f};
#define T(n, c, t, r) __attribute__((noinline)) static int n(t a, t b) { int x; \
  __asm__("fcmp %" r "1, %" r "2\n b." c " 1f\n mov %w0, #0\n b 2f\n1: mov %w0, #1\n2: cmp %w0, #0\n" : "=r"(x) : "w"(a), "w"(b) : "cc"); return x; }
#define L(n, c, t, r) __attribute__((noinline)) static int n(t a, t b) { int x = 0; \
  __asm__("1: add %w0, %w0, #1\n cmp %w0, #3\n b.eq 2f\n fcmp %" r "1, %" r "2\n b." c " 1b\n2:" : "+r"(x) : "w"(a), "w"(b) : "cc"); return x; }
/* two branches on one comparison, and a value that needs the flags later */
#define P(n, c, t, r) __attribute__((noinline)) static int n(t a, t b) { int x; \
  __asm__("fcmp %" r "1, %" r "2\n b.gt 1f\n b." c " 2f\n mov %w0, #0\n b 3f\n1: mov %w0, #1\n b 3f\n2: mov %w0, #2\n3: cmp %w0, #0" : "=r"(x) : "w"(a), "w"(b) : "cc"); return x; }
#define K(n, c, t, r) __attribute__((noinline)) static int n(t a, t b) { int x; \
  __asm__("fcmp %" r "1, %" r "2\n b." c " 1f\n cset %w0, vs\n b 2f\n1: cset %w0, mi\n add %w0, %w0, #2\n2:" : "=r"(x) : "w"(a), "w"(b) : "cc"); return x; }
#define C(X) X(eq) X(ne) X(cs) X(cc) X(mi) X(pl) X(vs) X(vc) X(hi) X(ls) X(ge) X(lt) X(gt) X(le)
#define DEF(c) T(td_##c, #c, double, "d") T(tf_##c, #c, float, "s") L(ld_##c, #c, double, "d") L(lf_##c, #c, float, "s") P(pd_##c, #c, double, "d") P(pf_##c, #c, float, "s") K(kd_##c, #c, double, "d") K(kf_##c, #c, float, "s")
C(DEF)
int main(void) {
  unsigned h = 0;
  for (int q = 0; q < 3; q++)
#define RUN(c) { unsigned long a=0,b=0; for (int i=0;i<12;i++) for (int j=0;j<12;j++) { a = a*3 + td_##c(D[i],D[j]) + 7*tf_##c(F[i],F[j]); b = b*3 + ld_##c(D[i],D[j]) + 7*lf_##c(F[i],F[j]); a = a*5 + pd_##c(D[i],D[j]) + 9*pf_##c(F[i],F[j]); b = b*5 + kd_##c(D[i],D[j]) + 9*kf_##c(F[i],F[j]); } h++; printf(#c " %lx %lx\n", a, b); }
  C(RUN)
  int64_t n = 123456789012; double t = (double)n / 1e9, e = t + 0.25; int k = 0;
  while ((double)n / 1e9 < e) { n += 1000000; k++; }
  printf("loop %d %u\n", k, h);
  return 0;
}
