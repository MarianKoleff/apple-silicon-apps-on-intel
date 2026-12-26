/* damaged LIBRARY...: loads each; prints how many were taken. With -DLIB: the library, large enough (6 MB) for its pages to be checked by several threads. */
#include <dlfcn.h>
#include <stdio.h>
#ifdef LIB
__asm__(".const\n.globl _bulk\n.p2align 4\n_bulk:\n.fill 750000, 8, 0x0102030405060708\n");
extern const unsigned char bulk[];
int answer(void) { return bulk[5999999]; }
#else
int main(int argc, char **argv)
{
    int taken = 0;
    for (int i = 1; i < argc; i++) {
        void *h = dlopen(argv[i], RTLD_NOW);
        int (*f)(void) = h ? (int (*)(void))dlsym(h, "answer") : NULL;
        if (!f) { printf("%s\n", dlerror()); continue; }
        taken++;
        printf("%s: %d\n", argv[i], f());
    }
    printf("taken %d of %d\n", taken, argc - 1);
    return 0;
}
#endif
