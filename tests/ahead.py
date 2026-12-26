#!/usr/bin/env python3
"""ahead.py source N: a C program of N functions with branches, loops and floating point, run by four threads while a timer signal
interrupts them, by a child after fork, and (its second half) in a library that is loaded, unloaded and loaded again.
ahead.py damage FILE HOW: a list of block addresses (runtime/src/ahead.inc) made wrong: cut, flip, shift, random, other."""
import random, struct, sys
if sys.argv[1] == 'source':
    n = int(sys.argv[2]); R = random.Random(7)
    print('#include <dlfcn.h>\n#include <pthread.h>\n#include <signal.h>\n#include <stdint.h>\n#include <stdio.h>\n#include <stdlib.h>\n#include <string.h>\n#include <sys/time.h>\n#include <sys/wait.h>\n#include <unistd.h>\ntypedef uint64_t u; typedef double d;')
    print('#pragma STDC FP_CONTRACT OFF')
    for k in range(n):
        print('#if %s' % ('LIB' if k >= n // 2 else '!LIB'))
        print('__attribute__((noinline)) static u f%d(u a, d *x) { u b = a ^ %dull; d y = *x;' % (k, R.randrange(1 << 60)))
        for _ in range(R.randrange(2, 6)):
            c = R.randrange(7)
            if c == 0: print(' for (int i = 0; i < %d; i++) { b = b * %d + (a >> (i & 31)); if (b & %d) a += b; }' % (R.randrange(2, 7), R.randrange(3, 999) | 1, 1 << R.randrange(8)))
            elif c == 1: print(' if ((b & %d) > %d) { y = y * %r + (d)(b & 255); } else y -= %r;' % (1023, R.randrange(1023), R.uniform(.1, .9), R.uniform(0, 9)))
            elif c == 2: print(' switch (b %% %d) { case 0: a -= 3; break; case 1: a ^= b << 5; break; case 2: b += a >> 7; break; case 3: y += 1.5; break; default: b = b << 13 | b >> 51; }' % R.randrange(3, 9))
            elif c == 3: print(' if (y > %r) { y /= 3; a++; } if (y != y) y = 0;' % R.uniform(-50, 500))
            elif c == 4: print(' b = (u)(int64_t)(y * 16) + b * 31;')
            elif c == 5: print(' if ((int64_t)a < (int64_t)b) { u t = a; a = b; b = t; }')
            else: print(' a = (a << 7 | a >> 57) + (uint32_t)b;')
        print(' *x = y; return a + b; }\n#endif')
    for l, lo, hi in (('LIB', n // 2, n), ('!LIB', 0, n // 2)): print('#if %s\ntypedef u (*fn)(u, d *); static const fn fs[] = {%s};\n#endif' % (l, ','.join('f%d' % k for k in range(lo, hi))))
    print('''u SUM(int from, int turns) { u h = 14695981039346656037ull + (u)from; d x = from;
 for (int t = 0; t < turns; t++) for (unsigned k = 0; k < sizeof fs / sizeof *fs; k++) h = (h ^ fs[(k * 7 + (unsigned)from) % (sizeof fs / sizeof *fs)](h, &x)) * 1099511628211ull;
 u y; memcpy(&y, &x, 8); return h ^ y; }
#if !LIB
static volatile sig_atomic_t hits; static void tick(int s, siginfo_t *i, void *u) { (void)s; (void)i; (void)u; hits++; }
static u out[4]; static void *run(void *a) { long k = (long)a; out[k] = SUM((int)k, 3); return NULL; }
int main(int c, char **v) { int secs = c > 2 ? atoi(v[2]) : 0;
 struct sigaction s = {.sa_sigaction = tick, .sa_flags = SA_SIGINFO | SA_RESTART}; sigaction(SIGALRM, &s, NULL);
 struct itimerval it = {{0, 1000}, {0, 1000}}; setitimer(ITIMER_REAL, &it, NULL);
 u lib = 0; for (int k = 0; k < 2; k++) { void *h = dlopen(v[1], RTLD_NOW); u (*g)(int, int) = h ? (u (*)(int, int))dlsym(h, "lib_sum") : NULL; if (!g) { printf("no library: %s\\n", dlerror()); return 1; } lib = lib * 3 + g(k, 2); if (!k) dlclose(h); }
 pthread_t t[4]; for (long k = 0; k < 4; k++) pthread_create(&t[k], NULL, run, (void *)k);
 int p[2]; pipe(p); pid_t child = fork(); if (!child) { u r = SUM(9, 2); write(p[1], &r, 8); _exit(0); }
 u kid = 0; read(p[0], &kid, 8); waitpid(child, NULL, 0); for (int k = 0; k < 4; k++) pthread_join(t[k], NULL);
 u last = SUM(5, 2); it = (struct itimerval){{0, 0}, {0, 0}}; setitimer(ITIMER_REAL, &it, NULL);
 printf("%llx %llx %llx %llx child %llx lib %llx last %llx signals %d\\n", out[0], out[1], out[2], out[3], kid, lib, last, hits > 0); fflush(stdout);
 for (int k = 0; k < secs * 10; k++) usleep(100000); return 0; }
#endif''')
else:
    p, how = sys.argv[2:4]; b = bytearray(open(p, 'rb').read()); R = random.Random(3)
    if how == 'cut': b = b[:len(b) // 2]
    elif how == 'flip': b[len(b) // 2] ^= 64
    else:
        w = list(struct.unpack('<%dI' % ((len(b) - 32) // 4), b[32:])); at = 0
        while at + 5 <= len(w):
            n = w[at + 4]; o = w[at + 5:at + 5 + n]
            if how == 'shift': o = [(x & ~3) + 4 | 3 for x in o]
            elif how == 'random': o = [x * 4 | 3 for x in sorted(R.sample(range(1 << 28), n))]
            elif how == 'other': o = [k * 4 | 3 for k in range(n)]           # the header, the first functions' middles
            w[at + 5:at + 5 + n] = o; at += 5 + n
        h = 0x9E3779B97F4A7C15 ^ len(w)
        for x in w: h = (h ^ x) * 0x100000001B3 & (1 << 64) - 1
        m, _, words, looks = struct.unpack('<4Q', b[:32]); b = struct.pack('<4Q', m, h, words, looks) + struct.pack('<%dI' % len(w), *w)
    open(p, 'wb').write(b)
