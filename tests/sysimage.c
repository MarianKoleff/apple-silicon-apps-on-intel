/* sysimage.c: src/sysimage.c answers as dyld does: which system library an address is in, and what dladdr says of it; and
 * where dlsym finds a name in a library that passes on others. Native x86_64:
 *   clang -arch x86_64 -Iruntime/include tests/sysimage.c runtime/src/sysimage.c -framework AppKit -o sysimage */
#include <dlfcn.h>
#include <pthread.h>
#include <mach-o/dyld.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "hao/sysimage.h"
#undef dladdr
void hao_crit_enter(void) {}
void hao_crit_leave(void) {}
extern const struct mach_header *dyld_image_header_containing_address(const void *);
extern const char *dyld_image_path_containing_address(const void *);
extern const void *_dyld_get_shared_cache_range(size_t *);
static _Atomic long asked, wrong, named, exact;
static int same(const char *a, const char *b) { return a == b || (a && b && !strcmp(a, b)); }
static void one(const void *a)
{
    Dl_info x = {0}, y = {0};
    int r = dladdr(a, &x), s = hao_sys_dladdr(a, &y);
    asked++;
    if (x.dli_sname) named++;
    if (x.dli_saddr == a) exact++;
    if (!r != !s || (r && (!same(x.dli_fname, y.dli_fname) || x.dli_fbase != y.dli_fbase || !same(x.dli_sname, y.dli_sname) || x.dli_saddr != y.dli_saddr)) ||
        hao_image_header_at(a) != dyld_image_header_containing_address(a) || !same(hao_image_path_at(a), dyld_image_path_containing_address(a)))
        if (wrong++ < 12) printf("%p: dyld %d %s %s %p, here %d %s %s %p\n", a, r, x.dli_fname, x.dli_sname, x.dli_saddr, s, y.dli_fname, y.dli_sname, y.dli_saddr);
}
static void *run(void *arg)
{
    unsigned short seed[3] = {(unsigned short)(long)arg, 7, 9};
    const char *libs[] = {"/usr/lib/swift/libswiftCore.dylib", "AppKit", "Foundation", "CoreFoundation", "libobjc", "libsystem_c", "libsystem_malloc", "QuartzCore"};
    size_t span = 0;
    const char *lo = _dyld_get_shared_cache_range(&span);
    for (int k = 0; k < 40; k++) one(lo + (size_t)(erand48(seed) * (double)span));      /* anywhere, the gaps between libraries too */
    for (int l = 0; l < 8; l++)
        for (uint32_t i = 0; i < _dyld_image_count(); i++) {
            const char *n = _dyld_get_image_name(i);
            if (!strstr(n, libs[l])) continue;
            const struct mach_header_64 *mh = (const void *)_dyld_get_image_header(i);
            const uint8_t *lc = (const uint8_t *)(mh + 1);
            for (uint32_t k = 0; k < mh->ncmds; k++, lc += ((const struct load_command *)(const void *)lc)->cmdsize) {
                const struct segment_command_64 *sg = (const void *)lc;
                if (sg->cmd != LC_SEGMENT_64 || strncmp(sg->segname, "__TEXT", 16)) continue;
                for (int j = 0; j < 500; j++) {
                    const char *a = (const char *)mh + (size_t)(erand48(seed) * (double)sg->vmsize);
                    one(a);
                    Dl_info d;
                    if (dladdr(a, &d) && d.dli_saddr) one(d.dli_saddr);       /* a symbol's own address */
                }
            }
            break;
        }
    return NULL;
}
/* names of the libraries UMBRELLA passes on, and of others: the handle must lead to what dlsym says */
static long passed, passed_wrong;
static void through(const char *umbrella, const char *in)
{
    void *h = dlopen(umbrella, RTLD_LAZY), *other = dlopen(in, RTLD_LAZY);
    if (!h || !other) return;
    for (uint32_t i = 0; i < _dyld_image_count(); i++) {
        if (strcmp(_dyld_get_image_name(i), in)) continue;
        const char *mh = (const char *)_dyld_get_image_header(i);
        unsigned short seed[3] = {5, 7, 9};
        for (int k = 0; k < 1500; k++) {
            Dl_info d;
            char name[1024];
            if (!dladdr(mh + (size_t)(erand48(seed) * 0x80000), &d) || !d.dli_sname || strcmp(d.dli_fname, in) || strlen(d.dli_sname) > 1000) continue;
            snprintf(name, sizeof name, "_%s", d.dli_sname);
            void *n = hao_reexport_handle(umbrella, name);
            if (!n) continue;
            passed++;
            if (dlsym(n, name + 1) != dlsym(h, name + 1) && passed_wrong++ < 5) printf("%s in %s: %p, dlsym %p\n", name, umbrella, dlsym(n, name + 1), dlsym(h, name + 1));
        }
    }
}
int main(void)
{
    dlopen("/usr/lib/swift/libswiftCore.dylib", RTLD_LAZY);
    dlopen("/System/Library/Frameworks/AppKit.framework/AppKit", RTLD_LAZY);
    pthread_t t[4];
    for (long k = 0; k < 4; k++) pthread_create(&t[k], NULL, run, (void *)(k + 1));
    for (int k = 0; k < 4; k++) pthread_join(t[k], NULL);
    one((void *)main); one(stdout); one(&t); one(NULL); one((void *)16);
#define F "/System/Library/Frameworks/"
    through("/usr/lib/libSystem.B.dylib", "/usr/lib/system/libsystem_c.dylib"); through("/usr/lib/libSystem.B.dylib", "/usr/lib/system/libsystem_kernel.dylib");
    through("/usr/lib/libSystem.B.dylib", "/usr/lib/system/libdispatch.dylib"); through("/usr/lib/libSystem.B.dylib", "/usr/lib/system/libsystem_m.dylib");
    through(F "Foundation.framework/Versions/C/Foundation", F "CoreFoundation.framework/Versions/A/CoreFoundation"); through(F "AppKit.framework/Versions/C/AppKit", F "Foundation.framework/Versions/C/Foundation");
    through(F "ApplicationServices.framework/Versions/A/ApplicationServices", F "CoreGraphics.framework/Versions/A/CoreGraphics"); through(F "SwiftUI.framework/Versions/A/SwiftUI", F "SwiftUICore.framework/Versions/A/SwiftUICore");
    if (hao_reexport_handle("/usr/lib/libSystem.B.dylib", "_no_such_name") || hao_reexport_handle("/no/such/library", "_malloc") || hao_reexport_handle("@rpath/x", "_malloc")) passed_wrong++;
    printf("sysimage: %ld addresses, %ld with a name, %ld at a symbol, %ld wrong; %ld passed on, %ld wrong\n", asked, named, exact, wrong, passed, passed_wrong);
    return wrong || passed_wrong || named < 1000 || passed < 200;
}
