// What does it cost to go between translated code and macOS? Nanoseconds for one call of each kind; build it for both processors and compare.
//   clang -arch arm64 -O2 -fobjc-arc -framework Foundation crossings.m -o c.arm64; clang -arch x86_64 ... -o c.x86_64; ./c.x86_64; hao ./c.arm64
#import <Foundation/Foundation.h>
#include <os/lock.h>
#include <pthread.h>
static double now(void) { return clock_gettime_nsec_np(CLOCK_UPTIME_RAW); }
extern id objc_retain(id); extern void objc_release(id);
@interface Own : NSObject { @public int n; } @property (nonatomic) int v; - (int)add:(int)x; - (BOOL)yes; @end
@interface Sub : Own @end
@implementation Own - (int)add:(int)x { return n += x; } - (BOOL)yes { return YES; } @end
@implementation Sub - (int)add:(int)x { return [super add:x]; } @end
static volatile long sink; static __attribute__((noinline)) int plain(int x) { __asm__ volatile(""); return x + 1; }
static int (*volatile pointer)(int) = plain;
#define T(name, count, setup, body) do { setup; double best = 1e18; for (int k = 0; k < 5; k++) { double s = now(); for (long i = 0; i < (count); i++) { body; } double e = now() - s; if (e < best) best = e; } \
    printf("%-34s %8.1f\n", name, best / (count)); } while (0)
int main(void) { @autoreleasepool { setvbuf(stdout, NULL, _IONBF, 0);
    Own *o = [Own new]; Sub *b = [Sub new]; NSArray *a = @[@1, @2, @3]; NSString *str = @"abc"; void *raw = (__bridge void *)o; CFArrayRef ca = (__bridge CFArrayRef)a;
    os_unfair_lock l = OS_UNFAIR_LOCK_INIT; __block long total = 0; void (^blk)(void) = ^{ total++; }; pthread_key_t key; pthread_key_create(&key, 0); dispatch_queue_t q = dispatch_queue_create("q", 0);
    os_unfair_lock *lp = &l;
    T("own function", 20000000, , sink += pointer((int)i));
    T("message to an own method", 3000000, , sink += [o add:1]);
    T("own method through super", 2000000, , sink += [b add:1]);
    T("message to macOS: -count", 3000000, , sink += a.count);
    T("message to macOS: -length", 3000000, , sink += str.length);
    T("message to nil", 3000000, Own *none = nil; __asm__ volatile("" : "+r"(none)), sink += [none add:1]);
    T("C function: CFArrayGetCount", 3000000, , sink += CFArrayGetCount(ca));
    T("CFRetain + CFRelease of own object", 3000000, , CFTypeRef r = CFRetain(raw); CFRelease(r));
    T("lock + unlock", 3000000, , os_unfair_lock_lock(lp); os_unfair_lock_unlock(lp));
    T("malloc + free", 2000000, , void *m = malloc(48); __asm__ volatile("" : : "r"(m)); free(m));
    T("thread value", 3000000, , sink += (long)pthread_getspecific(key));
    T("alloc + init + release", 500000, , @autoreleasepool { Own *x = [Own new]; sink += x->n; });
    T("block called by macOS", 500000, , dispatch_sync(q, blk));
    T("comparison called by macOS", 200, NSMutableArray *big = [NSMutableArray new]; for (int i = 0; i < 1000; i++) [big addObject:@((i * 7919) % 1000)],
      (void)[big sortedArrayUsingComparator:^NSComparisonResult(id p, id z) { total++; return NSOrderedSame; }]);
    T("isKindOfClass", 3000000, , sink += [a isKindOfClass:[NSDictionary class]]);
} return 0; }
