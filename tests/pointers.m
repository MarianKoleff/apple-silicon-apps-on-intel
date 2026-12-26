/* pointers: functions and blocks of the program handed to macOS in every register, in structures on the stack, in the heap and in data,
 * mixed with addresses that are nothing of the kind (runtime/src/blocks.c scan_pointers looks at all values at once and remembers
 * those that are plain data). A library with data at an address goes away and one with a function there comes: pointers A.dylib B.dylib */
#import <Foundation/Foundation.h>
#include <dlfcn.h>
#include <mach/mach.h>
#include <pthread.h>
static long calls, wrong;
static int up(const void *a, const void *b) { calls++; return *(const int *)a - *(const int *)b; }
static int up_r(void *x, const void *a, const void *b) { calls++; if (x != &calls) wrong++; return *(const int *)a - *(const int *)b; }
static const void *keep(CFAllocatorRef a, const void *v) { calls++; return v; }
static void drop(CFAllocatorRef a, const void *v) { calls++; }
static Boolean equal(const void *a, const void *b) { calls++; return a == b; }
static CFStringRef text(const void *v) { calls++; return CFStringCreateWithFormat(NULL, NULL, CFSTR("<%ld>"), (long)v); }
static const CFArrayCallBacks data_table = {0, keep, drop, text, equal};
static void *thread(void *x) { __atomic_add_fetch((long *)x, 1, __ATOMIC_RELAXED); return x; }
static void sorted(const int *v, int n) { for (int k = 1; k < n; k++) if (v[k - 1] > v[k]) { wrong++; return; } }
static void arrays(const CFArrayCallBacks *t)
{
    CFMutableArrayRef a = CFArrayCreateMutable(NULL, 0, t);
    for (long k = 1; k < 6; k++) CFArrayAppendValue(a, (void *)k);
    if (!CFArrayContainsValue(a, CFRangeMake(0, 5), (void *)3L) || CFArrayContainsValue(a, CFRangeMake(0, 5), (void *)9L)) wrong++;
    CFStringRef s = CFCopyDescription(a);
    if (CFStringFind(s, CFSTR("<4>"), 0).location == kCFNotFound) wrong++;
    CFRelease(s);
    CFRelease(a);
}
static int fill(int *v) { for (int k = 0; k < 40; k++) v[k] = (k * 7919 + (int)calls) & 1023; return 40; }
int main(int c, char **v)
{
    int n[40];
    long before;
    static long threads;
    CFArrayCallBacks *heap = malloc(sizeof *heap);
    for (int round = 0; round < 300; round++) @autoreleasepool {
        before = calls; qsort(n, fill(n), 4, up); sorted(n, 40); if (calls == before) wrong++;
        before = calls; qsort_r(n, fill(n), 4, &calls, up_r); sorted(n, 40); if (calls == before) wrong++;
        before = calls; qsort_b(n, fill(n), 4, ^int(const void *a, const void *b) { calls++; return *(const int *)a - *(const int *)b; }); sorted(n, 40); if (calls == before) wrong++;
        if (!bsearch(&n[17], n, 40, 4, up)) wrong++;
        CFArrayCallBacks stack = {0, keep, drop, text, equal};
        *heap = stack;
        before = calls; arrays(&stack); arrays(heap); arrays(&data_table); if (calls - before < 30) wrong++;
        __block long in = 0;
        [@[@1, @2, @3] enumerateObjectsWithOptions:round & 1 ? NSEnumerationReverse : 0 usingBlock:^(id o, NSUInteger i, BOOL *stop) { in += [o intValue] * (long)(i + 1); }];
        if (in != 14) wrong++;
        NSArray *s = [@[@"b", @"c", @"a"] sortedArrayUsingComparator:^NSComparisonResult(id a, id b) { return [a compare:b]; }];
        if (![[s componentsJoinedByString:@""] isEqual:@"abc"]) wrong++;
        NSString *r = [@"a1b2" stringByReplacingOccurrencesOfString:@"[0-9]" withString:@"" options:NSRegularExpressionSearch range:NSMakeRange(0, 4)];
        if (![r isEqual:@"ab"]) wrong++;
        if (round % 10 == 0) { pthread_t t; void *x; pthread_create(&t, NULL, thread, &threads); pthread_join(t, &x); if (x != &threads) wrong++; }
        dispatch_group_t g = dispatch_group_create();
        dispatch_group_async(g, dispatch_get_global_queue(0, 0), ^{ __atomic_add_fetch(&threads, 1, __ATOMIC_RELAXED); });
        dispatch_group_wait(g, DISPATCH_TIME_FOREVER);
    }
    if (threads != 330) wrong++;
    /* memory given back and taken again: plain, then a block in it */
    for (int round = 0; round < 50; round++) {
        vm_address_t m = 0x5000000000;
        if (vm_allocate(mach_task_self(), &m, 16384, VM_FLAGS_FIXED)) continue;
        *(long *)m = 5;
        if (strnlen((char *)m, 8) != 1) wrong++;
        long got = 0, *to = &got;
        int (^b)(const void *, const void *) = ^int(const void *x, const void *y) { ++*to; return *(const int *)x - *(const int *)y; };
        memcpy((void *)m, (__bridge void *)b, 40);
        qsort_b(n, fill(n), 4, (__bridge id)(void *)m); sorted(n, 40); if (!got) wrong++;
        vm_deallocate(mach_task_self(), m, 16384);
        if (write(-1, (void *)m, 8) != -1) wrong++;
    }
    int same = 0;
    for (int round = 0; round < 20; round++) {
        void *a = dlopen(v[1], RTLD_NOW), *x = a ? dlsym(a, "thing") : NULL;
        if (!x) { printf("%s\n", dlerror()); return 1; }
        for (int k = 0; k < 20; k++) if (!memchr(x, 0, 4096)) wrong++;
        dlclose(a);
        void *b = dlopen(v[2], RTLD_NOW), *f = b ? dlsym(b, "thing") : NULL;
        if (!f) return 1;
        same += f == x;
        qsort(n, fill(n), 4, (int (*)(const void *, const void *))f); sorted(n, 40);
        dlclose(b);
    }
    printf("pointers: %ld calls back, %d of 20 at a used address, %ld wrong\n", calls, same, wrong);
    return wrong != 0;
}
