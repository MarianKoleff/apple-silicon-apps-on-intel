/* What JavaScriptCore (Bun: Claude Code, many agent tools) does at start.
 * 1. "Are the lowest pages unmapped?": the page size, or the size of __PAGEZERO if getsegmentdata gives NULL for
 *    it, with the header found by name (dlsym in the main program). Its ready-made code runs only if the answer is at least one page of an ARM Mac (16 KB).
 * 2. Addresses between two segments of the program are passed to system functions. Nothing may read there. */
#include <crt_externs.h>
#include <dlfcn.h>
#include <mach-o/getsect.h>
#include <pthread.h>
#include <stdio.h>
#include <sys/mman.h>
#include <unistd.h>
__attribute__((section("__FAR,__far"))) int far_away = 7;     /* linked far from the rest: -segaddr */
int near_by = 5;
int my_symbol(void) { return near_by; }
int main(void)
{
    unsigned long size = 0, page = (unsigned long)sysconf(_SC_PAGESIZE);
    const void *header = dlsym(RTLD_MAIN_ONLY, "_mh_execute_header");
    const void *zero = header ? getsegmentdata(header, "__PAGEZERO", &size) : 0;
    unsigned long lowest = !zero && size > page ? size : page;
    void *where[] = {RTLD_DEFAULT, RTLD_MAIN_ONLY, RTLD_SELF, RTLD_NEXT, dlopen(0, RTLD_LAZY)};
    int names = 0;
    for (int k = 0; k < 5; k++)
        names += dlsym(where[k], "my_symbol") == (k == 3 ? 0 : (void *)my_symbol) &&
                 dlsym(where[k], "_mh_execute_header") == (k == 3 ? 0 : (void *)_NSGetMachExecuteHeader());
    printf("names %s\n", names == 5 ? "ok" : "WRONG");
    printf("lowest %s\n", header && (lowest & -page) >= 0x4000 ? "ok" : "TOO LOW");
    unsigned long text = 0;
    printf("text %s\n", getsegmentdata(header, "__TEXT", &text) == header && text ? "ok" : "WRONG");
    fflush(stdout);
    char *gap = (char *)(((unsigned long)&far_away & ~0x3ffful) - 0x100000);
    pthread_key_t key;
    pthread_key_create(&key, 0);
    for (int k = 0; k < 64; k++) {
        char *p = gap + k * 0x1000;
        pthread_setspecific(key, p);
        madvise(p, 0x1000, MADV_NORMAL);
        msync(p, 0x1000, MS_ASYNC);
        mprotect(p, 0x1000, PROT_NONE);
        write(-1, p, 0);
        dladdr(p, &(Dl_info){0});
    }
    printf("gap ok %d\n", far_away + near_by);
}
