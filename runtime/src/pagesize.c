/*
 * hao — the memory page size as translated code sees it (LOCAL ADDITION).
 *
 * An ARM Mac has 16 KB pages, an Intel Mac 4 KB. ARM programs are laid out for 16 KB, and many have the size built in
 * and also ask for it; told 4 KB, the two halves of one program disagree. WebKit's JavaScript engine in Bun put guard
 * pages of the size it was told around a block that the built-in size then had to divide (a program made with Bun
 * 0.1.11 stopped at start). So a guest that is told of an ARM processor (hostcpu.c) is told 16 KB from every source:
 *
 *   getpagesize, sysconf, sysctl, host_page_size, the vm_page_* and vm_kernel_page_* variables, the commpage.
 *
 * 16 KB is a multiple of 4 KB, so every range the guest makes from it is a valid one here; mappings the system places
 * are on 16 KB already (interpose.c, guest_mmap). What counts in pages counts in the guest's:
 *
 *   sysconf(_SC_PHYS_PAGES), the vm.page_* counts, host_statistics, mincore (one byte for each page: natively four
 *   times as many as the guest has room for), TASK_VM_INFO's page_size (interpose.c).
 *
 * valloc's result starts on a page. Native code, hao included, still sees the real size.
 */
#include "hao/runtime.h"
#include "hao/bridge.h"
#include <errno.h>
#include <mach/mach.h>
#include <malloc/malloc.h>
#include <pthread.h>
#include <stddef.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/sysctl.h>
#include <unistd.h>

#define PAGE_ARM ((uint64_t)HAO_GUEST_PAGE)
#define PTR(v) ((void *)(uintptr_t)hao_tbi(v))

bool hao_guest_page_bigger(void)
{
    static int r = -1;
    if (r < 0) r = getpagesize() < (int)PAGE_ARM;
    return r;
}
/* read at each query, like the processor's answers: they are decided after the program's signature is read */
static bool told_arm(void) { return hao_guest_page_bigger() && !hao_hostcpu_real(); }
static uint64_t per_page(void) { return PAGE_ARM / (uint64_t)getpagesize(); }

/* ---- sysctl: the native answer, changed in place (the size may be 4 or 8 bytes, as asked) */
static const struct { const char *name; bool count; } nodes[] = {
    {"hw.pagesize", false}, {"hw.pagesize32", false}, {"vm.pagesize", false},
    {"vm.pages", true}, {"vm.page_free_count", true}, {"vm.page_speculative_count", true}, {"vm.page_purgeable_count", true},
    {"vm.page_reusable_count", true}, {"vm.page_pageable_internal_count", true}, {"vm.page_pageable_external_count", true},
    {"vm.page_cleaned_count", true}, {"vm.page_realtime_count", true}, {"vm.page_free_wanted", true},
};
#define NNODES (sizeof nodes / sizeof *nodes)
static struct { int mib[CTL_MAXNAME]; size_t len; } mibs[NNODES];
static pthread_once_t mibs_once = PTHREAD_ONCE_INIT;
static void mibs_init(void)
{
    for (size_t k = 0; k < NNODES; k++) {
        mibs[k].len = CTL_MAXNAME;
        if (sysctlnametomib(nodes[k].name, mibs[k].mib, &mibs[k].len) != 0) mibs[k].len = 0;
    }
}

/* after a native sysctl that succeeded: by name, or by mib when there is no name */
void hao_page_sysctl(const char *name, const int *mib, size_t miblen, void *old, const size_t *oldlen)
{
    if (!old || !oldlen || (*oldlen != 4 && *oldlen != 8) || !told_arm()) return;
    if (name && strncmp(name, "hw.page", 7) && strncmp(name, "vm.page", 7)) return;
    bool legacy = !name && miblen == 2 && mib && mib[0] == CTL_HW && mib[1] == HW_PAGESIZE;   /* the old numbers have no name */
    if (!name && !legacy) pthread_once(&mibs_once, mibs_init);
    size_t k = 0;
    if (!legacy)
        for (; k < NNODES; k++)
            if (name ? !strcmp(name, nodes[k].name)
                     : mib && mibs[k].len && mibs[k].len == miblen && !memcmp(mib, mibs[k].mib, miblen * sizeof *mib)) break;
    if (k == NNODES) return;
    uint64_t v = 0;
    memcpy(&v, old, *oldlen);
    v = !legacy && nodes[k].count ? v / per_page() : PAGE_ARM;
    memcpy(old, &v, *oldlen);
}

/* ---- host_statistics: the fields that are numbers of pages, as far as the caller's buffer goes */
struct field { uint16_t at, size; };
#define F(s, f) {offsetof(struct s, f), sizeof(((struct s *)0)->f)}
static const struct field old_stats[] = {
    F(vm_statistics, free_count), F(vm_statistics, active_count), F(vm_statistics, inactive_count), F(vm_statistics, wire_count),
    F(vm_statistics, pageins), F(vm_statistics, pageouts), F(vm_statistics, purgeable_count), F(vm_statistics, speculative_count),
};
static const struct field new_stats[] = {
    F(vm_statistics64, free_count), F(vm_statistics64, active_count), F(vm_statistics64, inactive_count), F(vm_statistics64, wire_count),
    F(vm_statistics64, pageins), F(vm_statistics64, pageouts), F(vm_statistics64, purgeable_count), F(vm_statistics64, speculative_count),
    F(vm_statistics64, decompressions), F(vm_statistics64, compressions), F(vm_statistics64, swapins), F(vm_statistics64, swapouts),
    F(vm_statistics64, compressor_page_count), F(vm_statistics64, throttled_count), F(vm_statistics64, external_page_count),
    F(vm_statistics64, internal_page_count), F(vm_statistics64, total_uncompressed_pages_in_compressor),
};
static void scale(void *info, size_t bytes, const struct field *f, size_t n)
{
    for (size_t k = 0; k < n; k++) {
        if ((size_t)f[k].at + f[k].size > bytes) continue;
        uint64_t v = 0;
        memcpy(&v, (char *)info + f[k].at, f[k].size);
        v /= per_page();
        memcpy((char *)info + f[k].at, &v, f[k].size);
    }
}

/* One byte for each guest page: what any of its native pages is. The range is the arm64 kernel's: down to a page, whole pages. */
static int guest_mincore(uint64_t a, uint64_t n, char *vec)
{
    uint64_t start = a & ~(PAGE_ARM - 1), pages = (n + PAGE_ARM - 1) / PAGE_ARM, per = per_page();
    char part[1024];
    uint64_t step = sizeof part / per;
    for (uint64_t k = 0; k < pages; k += step) {
        uint64_t m = pages - k < step ? pages - k : step;
        if (mincore((void *)(uintptr_t)(start + k * PAGE_ARM), (size_t)(m * PAGE_ARM), part) != 0) return -1;
        for (uint64_t i = 0; i < m; i++) {
            char any = 0;
            for (uint64_t j = 0; j < per; j++) any |= part[i * per + j];
            vec[k + i] = any;
        }
    }
    return 0;
}

enum { PG_SIZE, PG_SYSCONF, PG_HOST_SIZE, PG_KERNEL_SIZE, PG_STATS, PG_STATS64, PG_MINCORE, PG_VALLOC, PG_ZONE_VALLOC };
static void trap_page(hao_thread *t, uint64_t which)
{
    uint64_t *x = t->cpu.x;
    bool arm = told_arm();
    switch (which) {
    case PG_SIZE: x[0] = arm ? PAGE_ARM : (uint64_t)getpagesize(); return;
    case PG_SYSCONF: {
        int name = (int)x[0];
        long v = sysconf(name);
        if (arm && v > 0) {
            if (name == _SC_PAGESIZE) v = (long)PAGE_ARM;
            else if (name == _SC_PHYS_PAGES) v /= (long)per_page();
        }
        x[0] = (uint64_t)v;
        return;
    }
    case PG_HOST_SIZE: case PG_KERNEL_SIZE: {
        vm_size_t *out = PTR(x[1]);
        kern_return_t kr = which == PG_HOST_SIZE ? host_page_size((host_t)x[0], out) : _host_page_size((host_t)x[0], out);
        if (kr == KERN_SUCCESS && arm) *out = (vm_size_t)PAGE_ARM;
        x[0] = (uint32_t)kr;
        return;
    }
    case PG_STATS: case PG_STATS64: {
        host_flavor_t flavor = (host_flavor_t)x[1];
        void *info = PTR(x[2]);
        mach_msg_type_number_t *count = PTR(x[3]);
        kern_return_t kr = which == PG_STATS ? host_statistics((host_t)x[0], flavor, info, count) : host_statistics64((host_t)x[0], flavor, info, count);
        if (kr == KERN_SUCCESS && arm && info && count) {
            size_t bytes = (size_t)*count * sizeof(integer_t);
            if (flavor == HOST_VM_INFO) scale(info, bytes, old_stats, sizeof old_stats / sizeof *old_stats);
            else if (which == PG_STATS64 && flavor == HOST_VM_INFO64) scale(info, bytes, new_stats, sizeof new_stats / sizeof *new_stats);
        }
        x[0] = (uint32_t)kr;
        return;
    }
    case PG_MINCORE:
        x[0] = (uint64_t)(int64_t)(arm ? guest_mincore(x[0], x[1], PTR(x[2])) : mincore((void *)(uintptr_t)x[0], (size_t)x[1], PTR(x[2])));
        return;
    case PG_VALLOC: {
        void *p = NULL;
        if (!arm) p = valloc((size_t)x[0]);
        else {
            int e = posix_memalign(&p, (size_t)PAGE_ARM, (size_t)x[0]);
            if (e) { p = NULL; errno = e; }
        }
        x[0] = (uint64_t)(uintptr_t)p;
        return;
    }
    case PG_ZONE_VALLOC: {
        malloc_zone_t *z = PTR(x[0]);
        x[0] = (uint64_t)(uintptr_t)(arm ? malloc_zone_memalign(z, (size_t)PAGE_ARM, (size_t)x[1]) : malloc_zone_valloc(z, (size_t)x[1]));
        return;
    }
    }
}

static const struct { const char *name; uint64_t which; } traps[] = {
    {"_getpagesize", PG_SIZE}, {"_sysconf", PG_SYSCONF}, {"_host_page_size", PG_HOST_SIZE}, {"__host_page_size", PG_KERNEL_SIZE},
    {"_host_statistics", PG_STATS}, {"_host_statistics64", PG_STATS64}, {"_mincore", PG_MINCORE},
    {"_valloc", PG_VALLOC}, {"_malloc_zone_valloc", PG_ZONE_VALLOC},
};
static hao_name_index traps_index = HAO_NAME_INDEX(traps, NULL);

bool hao_pagesize_interpose(const char *name, uint64_t *addr)
{
    long k = hao_name_find(&traps_index, name);
    if (k < 0) return false;
    *addr = hao_trap_address(traps[k].name, trap_page, traps[k].which);
    return true;
}
void hao_pagesize_interpose_names(hao_name_fn cb, void *ctx) { hao_name_each(&traps_index, cb, ctx); }

/* ---- the variables: the guest's imports (and dlsym) get these */
static const vm_size_t arm_size = PAGE_ARM, arm_mask = PAGE_ARM - 1;
static const int arm_shift = 14;
bool hao_page_variable(const char *name, uint64_t *addr)
{
    if (!name || strncmp(name, "_vm_", 4)) return false;
    const char *s = name + 4;
    if (!strncmp(s, "kernel_", 7)) s += 7;
    const void *v = !strcmp(s, "page_size") ? (const void *)&arm_size : !strcmp(s, "page_mask") ? (const void *)&arm_mask
                  : !strcmp(s, "page_shift") ? (const void *)&arm_shift : NULL;
    if (!v || !told_arm()) return false;
    *addr = (uint64_t)(uintptr_t)v;
    return true;
}
