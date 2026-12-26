/* no_table: a library linked without the list of where its functions begin (-no_function_starts, stripped: Electron's is one).
 * macOS calls its functions through every kind of pointer; a table of constants inside its code, right after a function's end, is
 * handed to macOS as data and must arrive as it is. LIB: built with -DLIB as the library. Prints "no_table ok" and, from a runtime
 * started with HAO_NX_STATS=1, how many calls went through a processor fault. */
#include <Block.h>
#include <CoreFoundation/CoreFoundation.h>
#include <dispatch/dispatch.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
int check(int rounds);
#ifdef LIB
__asm__(".text\nret\n.globl _plain\n.private_extern _plain\n.p2align 4\n_plain:\n.long 0x428a2f98\n.long 0x71374491\n.long 0xb5c0fbcf\n.long 0xe9b5dba5\n"
        ".long 0x91000400\n.long 0xd65f03c0\n.p2align 2\n");
extern const unsigned plain[6];
static int leaf(const void *a, const void *b) { return *(const unsigned short *)a - *(const unsigned short *)b; }
static int calls;
static __attribute__((noinline)) void bump(int n) { calls += n; }
static int deep(const void *a, const void *b) { bump(1); int v[4] = {0}; memcpy(v, a, 4); memcpy(v + 1, b, 4); return (v[0] > v[1]) - (v[0] < v[1]); }
static void observe(CFRunLoopObserverRef o, CFRunLoopActivity a, void *p) { (void)o; (void)a; bump(1); ++*(int *)p; }
static const void *keep(const void *p) { ++*(int *)p; return p; }
static void drop(const void *p) { --*(int *)p; }
static void work(void *p) { bump(1); ++*(int *)p; }
int check(int rounds)
{
    int bad = 0, seen = 0, refs = 0;
    static const unsigned want[6] = {0x428a2f98, 0x71374491, 0xb5c0fbcf, 0xe9b5dba5, 0x91000400, 0xd65f03c0};
    CFRunLoopObserverContext c = {0, &refs, keep, drop, NULL};
    c.info = &seen; c.retain = NULL; c.release = NULL;
    CFRunLoopObserverRef o = CFRunLoopObserverCreate(NULL, kCFRunLoopAllActivities, true, 0, observe, &c);
    CFRunLoopAddObserver(CFRunLoopGetCurrent(), o, kCFRunLoopDefaultMode);
    CFArrayCallBacks cb = {0, NULL, NULL, NULL, NULL};
    dispatch_queue_t q = dispatch_queue_create("t", NULL);
    __block int blocks = 0; int counted = 0;
    for (int k = 0; k < rounds; k++) {
        unsigned got[6]; memcpy(got, plain, sizeof got); bad += memcmp(got, want, sizeof got) != 0;
        CFDataRef d = CFDataCreate(NULL, (const UInt8 *)plain, sizeof got); bad += memcmp(CFDataGetBytePtr(d), want, sizeof got) != 0; CFRelease(d);
        unsigned short s[8] = {1, 3, 5, 7, 9, 11, 13, 15}, key = (unsigned short)(2 * (k & 7) + 1);
        bad += bsearch(&key, s, 8, 2, leaf) != s + (k & 7);
        int v[6] = {k, 5, -3, k * 7, 2, 0}; qsort(v, 6, 4, deep); for (int i = 1; i < 6; i++) bad += v[i - 1] > v[i];
        CFRunLoopRunInMode(kCFRunLoopDefaultMode, 0, true);
        const void *one = &refs; cb = (CFArrayCallBacks){0, NULL, NULL, NULL, NULL}; CFArrayRef a = CFArrayCreate(NULL, &one, 1, &cb); CFRelease(a);
        dispatch_sync_f(q, &counted, work); dispatch_sync(q, ^{ blocks++; });
        dispatch_block_t b = Block_copy(^{ blocks += seen > 0; }); dispatch_async(q, b); dispatch_sync(q, ^{}); Block_release(b);
    }
    bad += counted != rounds; bad += blocks != 2 * rounds; bad += seen < rounds; bad += refs != 0;
    return bad;
}
#else
int main(void) { int bad = check(500); printf("no_table %s\n", bad ? "WRONG" : "ok"); return bad != 0; }
#endif
