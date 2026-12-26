// The page size an ARM program is told: 16 KB from every source, and what is counted in pages is counted in the same ones.
#include <dlfcn.h>
#include <mach/mach.h>
#include <mach/mach_vm.h>
#include <mach/vm_page_size.h>
#include <malloc/malloc.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/sysctl.h>
#include <unistd.h>
static int bad;
static void is(const char *what, unsigned long long got, unsigned long long want)
{
    if (got != want) { printf("%s: %llu, not %llu\n", what, got, want); bad++; }
}
static unsigned long long by_name(const char *n, size_t size) { unsigned long long v = 0; return sysctlbyname(n, &v, &size, 0, 0) ? 0 : v; }
static unsigned long long by_mib(const char *n)
{
    int mib[8]; size_t len = 8, size = 8; unsigned long long v = 0;
    return sysctlnametomib(n, mib, &len) || sysctl(mib, (unsigned)len, &v, &size, 0, 0) ? 0 : v;
}
static int near(double a, double b) { return a > b * 0.7 && a < b * 1.3; }
int main(void)
{
    const unsigned long long P = 16384;
    is("getpagesize", getpagesize(), P); is("sysconf", sysconf(_SC_PAGESIZE), P);
    is("vm_page_size", vm_page_size, P); is("vm_page_mask", vm_page_mask, P - 1); is("vm_page_shift", vm_page_shift, 14);
    is("vm_kernel_page_size", vm_kernel_page_size, P); is("vm_kernel_page_mask", vm_kernel_page_mask, P - 1); is("vm_kernel_page_shift", vm_kernel_page_shift, 14);
    vm_size_t *found = dlsym(RTLD_DEFAULT, "vm_page_size"); is("dlsym vm_page_size", found ? *found : 0, P);
    int (*ask)(void) = (int (*)(void))dlsym(RTLD_DEFAULT, "getpagesize"); is("dlsym getpagesize", ask ? ask() : 0, P);
    vm_size_t v = 0; host_page_size(mach_host_self(), &v); is("host_page_size", v, P);
    v = 0; _host_page_size(mach_host_self(), &v); is("_host_page_size", v, P);
    is("hw.pagesize, 8 bytes", by_name("hw.pagesize", 8), P); is("hw.pagesize, 4 bytes", by_name("hw.pagesize", 4), P);
    is("hw.pagesize by number", by_mib("hw.pagesize"), P); is("vm.pagesize", by_name("vm.pagesize", 8), P);
    int old[2] = {CTL_HW, HW_PAGESIZE}, i = 0; size_t size = sizeof i; sysctl(old, 2, &i, &size, 0, 0); is("HW_PAGESIZE", i, P);
    is("commpage", *(unsigned char *)0xFFFFFC025, 14); is("commpage, kernel", *(unsigned char *)0xFFFFFC037, 14);
    task_vm_info_data_t t; mach_msg_type_number_t n = TASK_VM_INFO_COUNT;
    task_info(mach_task_self(), TASK_VM_INFO, (task_info_t)&t, &n); is("TASK_VM_INFO", t.page_size, P);

    // memory of this Mac, counted in pages three ways
    double all = (double)by_name("hw.memsize", 8);
    if (!near((double)sysconf(_SC_PHYS_PAGES) * P, all)) printf("_SC_PHYS_PAGES is not in 16 KB pages\n"), bad++;
    vm_statistics64_data_t s; n = HOST_VM_INFO64_COUNT; memset(&s, 0, sizeof s);
    host_statistics64(mach_host_self(), HOST_VM_INFO64, (host_info64_t)&s, &n);
    double sum = ((double)s.free_count + s.active_count + s.inactive_count + s.wire_count + s.compressor_page_count) * P;
    if (!near(sum, all)) printf("host_statistics64: %.1f of %.1f GB\n", sum / 1e9, all / 1e9), bad++;
    vm_statistics_data_t o; n = HOST_VM_INFO_COUNT; memset(&o, 0, sizeof o);
    host_statistics(mach_host_self(), HOST_VM_INFO, (host_info_t)&o, &n);
    if (!near((double)o.wire_count + o.active_count, (double)s.wire_count + s.active_count)) printf("host_statistics differs\n"), bad++;

    // mincore: a byte for each 16 KB page and not one more
    enum { N = 700 };
    char *m = mmap(0, N * P, PROT_READ | PROT_WRITE, MAP_ANON | MAP_PRIVATE, -1, 0), vec[N + 8];
    is("mmap on a page", (unsigned long)m % P, 0);
    memset(vec, 0x55, sizeof vec); m[3 * P + 5000] = 1; m[600 * P] = 1;
    is("mincore", mincore(m, N * P, vec), 0);
    is("page 3 is there", vec[3] & 1, 1); is("page 600 is there", vec[600] & 1, 1); is("page 4 is not", vec[4] & 1, 0); is("page 599 is not", vec[599] & 1, 0);
    for (int k = 0; k < 8; k++) is("after the last page", vec[N + k], 0x55);
    for (int k = 0; k < 40; k++) {
        void *a = valloc(100 + k), *b = malloc_zone_valloc(malloc_default_zone(), 5000 + k);
        is("valloc", (unsigned long)a % P, 0); is("malloc_zone_valloc", (unsigned long)b % P, 0);
        memset(a, 1, 100 + k); if (k & 1) free(a), free(b);
    }
    // a block with a guard page at both ends, as engines reserve their code
    size_t block = 64 << 20; char *g = mmap(0, block + 2 * getpagesize(), PROT_READ | PROT_WRITE, MAP_ANON | MAP_PRIVATE, -1, 0);
    is("first guard", mprotect(g, getpagesize(), PROT_NONE), 0); is("last guard", mprotect(g + block + getpagesize(), getpagesize(), PROT_NONE), 0);
    is("block between guards", (unsigned long)(g + getpagesize()) % P, 0); g[getpagesize()] = 1; g[getpagesize() + block - 1] = 1;
    // shared memory of 5000 bytes, given back as whole pages: a neighbour's memory stays (native memory fills the gaps)
    for (int k = 0; k < 300; k++) {
        memory_object_size_t bytes = 5000; mach_port_t entry = 0; mach_vm_address_t at = 0, view = 0; vm_prot_t c, x;
        is("memory entry", mach_make_memory_entry_64(mach_task_self(), &bytes, 0, MAP_MEM_NAMED_CREATE | VM_PROT_READ | VM_PROT_WRITE, &entry, 0), 0);
        is("size of the entry", bytes, P);
        is("mapped", mach_vm_map(mach_task_self(), &at, 5000, 0, VM_FLAGS_ANYWHERE, entry, 0, 0, VM_PROT_READ | VM_PROT_WRITE, VM_PROT_READ | VM_PROT_WRITE, VM_INHERIT_NONE), 0);
        is("second view", mach_vm_remap(mach_task_self(), &view, 5000, 0, VM_FLAGS_ANYWHERE, mach_task_self(), at, 0, &c, &x, VM_INHERIT_NONE), 0);
        is("on pages", (at | view) % P, 0);
        *(int *)at = 77 + k; is("the views are one memory", *(int *)view, 77 + k);
        ((char *)at)[P - 1] = 1; ((char *)view)[P - 1] = 1;   // the whole last page is there
        is("given back", mach_vm_deallocate(mach_task_self(), at, P) | mach_vm_deallocate(mach_task_self(), view, P), 0);
        mach_port_deallocate(mach_task_self(), entry);
    }
    // memory from the system lies on 4 KB pages: given back as the 16 KB pages the program knows, its neighbours stay
    enum { K = 200 }; processor_info_array_t info[K]; natural_t cpus = 0; mach_msg_type_number_t len = 0;
    for (int k = 0; k < K; k++) is("host_processor_info", host_processor_info(mach_host_self(), PROCESSOR_CPU_LOAD_INFO, &cpus, &info[k], &len), 0);
    int lost = 0, left = 0;
    for (int k = 0; k < K; k += 2) vm_deallocate(mach_task_self(), (vm_address_t)info[k], (len * sizeof(int) + vm_page_mask) & ~vm_page_mask);
    for (int k = 0; k < K; k++) {
        int copy[64]; mach_vm_size_t got = 0;
        int there = !mach_vm_read_overwrite(mach_task_self(), (mach_vm_address_t)info[k], len * sizeof(int), (mach_vm_address_t)copy, &got);
        if (k & 1) lost += !there; else left += there;
    }
    is("neighbours lost", lost, 0); is("blocks given back that are still there", left, 0);
    // a file's last page: zeros behind its end, also where a 4 KB page would have ended
    char path[] = "/tmp/hao-page.XXXXXX"; int fd = mkstemp(path); unlink(path);
    char text[8192]; memset(text, 'a', sizeof text); is("written", write(fd, text, sizeof text), sizeof text);
    char *file = mmap(0, sizeof text, PROT_READ, MAP_SHARED, fd, 0);
    is("behind the file", file[8192] | file[P - 1], 0); is("in the file", file[8191], 'a');
    printf(bad ? "%d wrong\n" : "one page size everywhere\n", bad);
    return bad != 0;
}
