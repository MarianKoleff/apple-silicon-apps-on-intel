/* LOCAL ADDITION: the functions that give an app a graphics processor. One that is not Apple's is shown to libhao_metal.dylib
 * (metal.m, beside this library) before the app gets it. That library brings Foundation and Metal, so it is loaded only here. */
#include "../include/hao/runtime.h"
#include "../include/hao/bridge.h"
#include <dlfcn.h>
#include <limits.h>
#include <pthread.h>
#include <stdio.h>
#include <string.h>

static void (*suit)(void *device);
static bool (*repair)(uintptr_t);                                 /* metal_copies.m */
static pthread_once_t once = PTHREAD_ONCE_INIT;
static void load(void)
{
    Dl_info info;
    const char *slash = dladdr((void *)load, &info) && info.dli_fname ? strrchr(info.dli_fname, '/') : NULL;
    char path[PATH_MAX];
    if (!slash || snprintf(path, sizeof path, "%.*s/libhao_metal.dylib", (int)(slash - info.dli_fname), info.dli_fname) >= (int)sizeof path) return;
    void *h = dlopen(path, RTLD_NOW | RTLD_LOCAL);
    if (!h) return;
    suit = (void (*)(void *))dlsym(h, "hao_metal_device");
    void (*guard)(void *, void *) = (void (*)(void *, void *))dlsym(RTLD_DEFAULT, "hao_identity_set_write_guard");
    void *begin = dlsym(h, "hao_metal_kernel_begin"), *end = dlsym(h, "hao_metal_kernel_end");
    if (guard && begin && end) guard(begin, end);
    __atomic_store_n(&repair, (bool (*)(uintptr_t))dlsym(h, "hao_metal_fault"), __ATOMIC_RELEASE);
}
/* from the fault handler (runtime.c): a write to a buffer that has a copy on the card, which may be done again now */
bool hao_metal_repaired(uint64_t address)
{
    bool (*f)(uintptr_t) = __atomic_load_n(&repair, __ATOMIC_ACQUIRE);
    return f && f((uintptr_t)address);
}
static void *shown(void *device)
{
    pthread_once(&once, load);
    if (device && suit) suit(device);
    return device;
}
static void *metal(const char *name)
{
    void *h = dlopen("/System/Library/Frameworks/Metal.framework/Metal", RTLD_LAZY | RTLD_LOCAL);
    void *f = h ? dlsym(h, name) : NULL;
    if (h) dlclose(h);                                            /* it stays: the app has it */
    return f;
}
enum { DEFAULT, ALL, DISPLAY };
static const char *const names[] = {"_MTLCreateSystemDefaultDevice", "_MTLCopyAllDevices", "_CGDirectDisplayCopyCurrentMetalDevice"};
static hao_name_index names_index = HAO_NAME_INDEX(names, NULL);

static void trap_metal(hao_thread *t, uint64_t which)
{
    hao_cpu *c = &t->cpu;
    void *r = NULL;
    if (which == DISPLAY) {
        void *(*f)(uint32_t) = (void *(*)(uint32_t))dlsym(RTLD_DEFAULT, "CGDirectDisplayCopyCurrentMetalDevice");
        r = f ? shown(f((uint32_t)c->x[0])) : NULL;
    } else {
        void *(*f)(void) = (void *(*)(void))metal(names[which] + 1);
        r = f ? f() : NULL;
        if (which == DEFAULT) shown(r);
        else if (r) {
            long (*count)(void *) = (long (*)(void *))dlsym(RTLD_DEFAULT, "CFArrayGetCount");
            void *(*at)(void *, long) = (void *(*)(void *, long))dlsym(RTLD_DEFAULT, "CFArrayGetValueAtIndex");
            for (long k = 0, n = count && at ? count(r) : 0; k < n; k++) shown(at(r, k));
        }
    }
    c->x[0] = (uint64_t)(uintptr_t)r;
}
bool hao_metal_interpose(const char *name, uint64_t *addr)
{
    const long i = hao_name_find(&names_index, name);
    if (i < 0) return false;
    *addr = hao_trap_address(name, trap_metal, (uint64_t)i);
    return true;
}
void hao_metal_interpose_names(hao_name_fn cb, void *ctx) { hao_name_each(&names_index, cb, ctx); }
