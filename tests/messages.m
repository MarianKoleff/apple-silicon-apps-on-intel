// Messages, retain counts and the runtime's helpers from translated code, in the cases where a shortcut could go wrong: a block as the
// object, exceptions through several levels, +initialize that throws, methods added and replaced later, forwarding, super, results of
// every size, a fault inside macOS, a signal at any moment. Built without ARC; prints "messages: N checks, W wrong".
#import <Foundation/Foundation.h>
#include <objc/runtime.h>
#include <objc/message.h>
#include <pthread.h>
#include <setjmp.h>
#include <signal.h>
#include <sys/time.h>
#include <sys/mman.h>
extern id objc_retain(id), objc_autorelease(id), objc_alloc_init(Class), objc_retainAutoreleasedReturnValue(id), objc_loadWeakRetained(id *), objc_opt_new(Class);
extern void objc_release(id), objc_storeStrong(id *, id), objc_destroyWeak(id *), objc_setProperty_nonatomic_copy(id, SEL, id, ptrdiff_t), *objc_autoreleasePoolPush(void), objc_autoreleasePoolPop(void *);
extern id objc_initWeak(id *, id), objc_storeWeak(id *, id);
extern BOOL objc_opt_isKindOfClass(id, Class), objc_opt_respondsToSelector(id, SEL);
extern Class objc_opt_class(id);
static _Atomic long checks, wrong, freed, ticks;
#define OK(c) do { checks++; if (!(c)) { wrong++; printf("wrong, line %d: %s\n", __LINE__, #c); } } while (0)
typedef struct { double a, b, c, d; } Four; typedef struct { long a, b, c; } Three;

@interface Base : NSObject { @public id slot; long n; } @end
@implementation Base
- (void)dealloc { freed++; objc_storeStrong(&slot, nil); [super dealloc]; }
- (long)add:(long)k { return n + k; }
- (double)half:(double)k { return k / 2 + n; }
- (Four)four:(double)k { return (Four){k, k + 1, k + 2, k + n}; }
- (Three)three { return (Three){n, n + 1, n + 2}; }
- (void)fail:(int)deep { if (deep) [self fail:deep - 1]; else [NSException raise:@"deep" format:@"%ld", n]; }
- (long)nested:(NSArray *)a { __block long s = 0; [a enumerateObjectsUsingBlock:^(id o, NSUInteger i, BOOL *stop) { s += [o add:(long)i]; }]; return s; }
@end
@interface Derived : Base @end
@implementation Derived
- (long)add:(long)k { return [super add:k] * 2; }
- (double)half:(double)k { return [super half:k] + 1; }
- (Four)four:(double)k { Four f = [super four:k]; f.d += 1; return f; }
- (void)fail:(int)deep { @try { [super fail:deep]; } @finally { n++; } }
- (NSUInteger)hash { return [super hash] ^ 1; }
@end
@interface Forwarder : NSObject { @public id to; } @end
@implementation Forwarder
- (NSMethodSignature *)methodSignatureForSelector:(SEL)s { return [to methodSignatureForSelector:s]; }
- (void)forwardInvocation:(NSInvocation *)i { [i invokeWithTarget:to]; }
@end
@interface Quick : NSObject { @public id to; } @end
@implementation Quick
- (id)forwardingTargetForSelector:(SEL)s { return to; }
@end
static int started;
@interface Late : NSObject @end
@implementation Late
+ (void)initialize { started++; [[NSArray array] count]; }
+ (int)value { return 7; }
+ (BOOL)resolveInstanceMethod:(SEL)s {
    if (s != @selector(madeLater)) return [super resolveInstanceMethod:s];
    class_addMethod(self, s, imp_implementationWithBlock(^long(id me) { return 42; }), "q@:"); return YES;
}
@end
@interface Late (More) - (long)madeLater; @end
@interface Broken : NSObject @end
@implementation Broken
+ (void)initialize { if (self == [Broken class]) [NSException raise:@"initialize" format:@"x"]; }
+ (int)value { return 1; }
@end
@interface Watcher : NSObject { @public long seen; } @end
@implementation Watcher
- (void)observeValueForKeyPath:(NSString *)k ofObject:(id)o change:(NSDictionary *)c context:(void *)x { seen += [c[NSKeyValueChangeNewKey] longValue]; }
@end
@interface Model : NSObject @property (nonatomic) long value; @property (nonatomic, copy) id block; @end
@implementation Model
- (void)dealloc { [_block release]; [super dealloc]; }
@end
static long other(id me, SEL s, long k) { return -k; }
static sigjmp_buf back; static void fault(int s) { siglongjmp(back, 1); }
static void tick(int s) { ticks++; }

static void once(long k)
{
    void *pool = objc_autoreleasePoolPush();
    Base *b = objc_alloc_init([Base class]); Derived *d = [Derived new]; b->n = k; d->n = k;
    OK([b add:3] == k + 3); OK([d add:3] == 2 * (k + 3)); OK([d half:4] == 3 + k);
    Four f = [d four:k]; OK(f.a == k && f.b == k + 1 && f.c == k + 2 && f.d == 2 * k + 1);
    Three t = [d three]; OK(t.a == k && t.b == k + 1 && t.c == k + 2);
    Base *none = nil; OK([none add:3] == 0); t = [none three]; OK(!t.a && !t.b && !t.c);
    OK([d hash] == (((NSUInteger (*)(id, SEL))[NSObject instanceMethodForSelector:@selector(hash)])(d, @selector(hash)) ^ 1));
    NSArray *a = [NSArray arrayWithObjects:b, d, b, nil]; OK([d nested:a] == k + 2 * (k + 1) + k + 2);
    @try { [d fail:4]; OK(0); } @catch (NSException *e) { OK([[e name] isEqual:@"deep"] && [[e reason] longLongValue] == k); } OK(d->n == k + 5); d->n = k;
    @try { [a objectAtIndex:9]; OK(0); } @catch (NSException *e) { OK([[e name] isEqual:NSRangeException]); }
    @try { [(id)d performSelector:NSSelectorFromString(@"nobody")]; OK(0); } @catch (NSException *e) { OK([[e name] isEqual:NSInvalidArgumentException]); }
    Forwarder *fw = [[Forwarder new] autorelease]; fw->to = d; OK([(Base *)fw add:1] == 2 * (k + 1)); OK([(Base *)fw half:4] == 3 + k);
    Quick *q = [[Quick new] autorelease]; q->to = d; OK([(Base *)q add:1] == 2 * (k + 1));
    // counts and helpers
    NSUInteger c = [b retainCount]; OK(objc_retain(b) == b); OK([b retainCount] == c + 1); objc_release(b); OK([b retainCount] == c);
    CFRetain(b); OK([b retainCount] == c + 1); CFRelease(b); objc_storeStrong(&b->slot, d); OK(b->slot == d); objc_storeStrong(&b->slot, nil);
    OK(objc_opt_isKindOfClass(d, [Base class]) == 1 && objc_opt_isKindOfClass(b, [Derived class]) == 0 && objc_opt_isKindOfClass(nil, [Base class]) == 0);
    OK(objc_opt_respondsToSelector(d, @selector(three)) == 1 && objc_opt_respondsToSelector(d, @selector(count)) == 0); OK(objc_opt_class(d) == [Derived class]);
    NSNumber *tag = [NSNumber numberWithLong:k]; OK(objc_retain(tag) == tag); objc_release(tag); OK([tag longValue] == k); OK(objc_retain(nil) == nil);
    // a block as the object: macOS runs and copies what it is given
    __block long got = 0; long (^stack)(long) = ^long(long x) { got += x; return x + k; };
    id kept = nil; objc_storeStrong(&kept, stack); OK(((long (^)(long))kept)(2) == k + 2); [[NSOperationQueue mainQueue] class];
    long (^copy)(long) = [stack copy]; OK(copy(1) == k + 1); id r = objc_retain((id)copy); OK(r == (id)copy); [@[r] enumerateObjectsUsingBlock:^(id o, NSUInteger i, BOOL *s) { ((long (^)(long))o)(4); }];
    objc_release(r); CFRetain(copy); CFRelease(copy); [copy release]; OK(got == 7); objc_storeStrong(&kept, nil);
    Model *m = [[Model new] autorelease]; long x = k; m.block = ^{ x + 1; }; OK([m.block isKindOfClass:NSClassFromString(@"NSBlock")]);
    dispatch_sync(dispatch_get_global_queue(0, 0), ^{ [b add:1]; got = 100; }); OK(got == 100);
    // weak references
    id weak; long before = freed; objc_initWeak(&weak, d); id w = objc_loadWeakRetained(&weak); OK(w == d); [w release]; [a class];
    // key-value observing swaps the class behind our back
    Watcher *o = [[Watcher new] autorelease]; m.value = 1; [m addObserver:o forKeyPath:@"value" options:NSKeyValueObservingOptionNew context:NULL]; m.value = 5; m.value = 6;
    [m removeObserver:o forKeyPath:@"value"]; m.value = 9; OK(o->seen == 11);
    [b release]; [d release]; objc_autoreleasePoolPop(pool); (void)before;
    OK(objc_loadWeakRetained(&weak) == nil); objc_destroyWeak(&weak);
}
static void *worker(void *p) { for (long k = 0; k < 400; k++) once(k * 3 + (long)p); return NULL; }
// numbers that look like addresses where nothing is mapped, and then something is: a block
static void empty_places(void)
{
    for (unsigned long k = 1; k < 200; k++) {
        unsigned long at = (0x100 + k) << 32; NSNumber *n = [NSNumber numberWithUnsignedLong:at]; OK([n unsignedLongValue] == at);
        if (k % 20) continue;
        void *p = mmap((void *)at, 16384, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANON | MAP_FIXED, -1, 0); OK(p == (void *)at); if (p != (void *)at) continue;
        __block unsigned long got = 0; void (^b)(void) = ^{ got = k; }; memcpy(p, (void *)b, 48);
        dispatch_sync(dispatch_get_global_queue(0, 0), (dispatch_block_t)p); OK(got == k); [@[@1, @2] enumerateObjectsUsingBlock:^(id o, NSUInteger i, BOOL *s) { got += i; }]; OK(got == k + 1);
        munmap(p, 16384); OK([[NSNumber numberWithUnsignedLong:at] unsignedLongValue] == at);
    }
}
// Swift keeps marks in the top bits of an object (a fixed string has the highest one): no address, and must not be read as one
static void marked(void)
{
#if __arm64__
    static long words[8] __attribute__((aligned(16))) = {1, 2, 3, 4};
    extern void swift_bridgeObjectRetain(void), swift_bridgeObjectRelease(void);
    for (int k = 0; k < 50; k++) {
        unsigned long v = 0x8000000000000000ul | (unsigned long)words, r = 0;
        __asm__ volatile("mov x20, %1\n mov x8, x20\n bl _swift_bridgeObjectRetain_x8\n mov %0, x0\n mov x9, x20\n bl _swift_bridgeObjectRelease_x9" : "=&r"(r) : "r"(v)
            : "x0", "x1", "x2", "x3", "x4", "x5", "x6", "x7", "x8", "x9", "x10", "x11", "x12", "x13", "x14", "x15", "x16", "x17", "x20", "x30", "memory", "cc");
        OK(r == v);
    }
#endif
}
int main(void)
{
    @autoreleasepool {
        OK([Late value] == 7 && [Late value] == 7 && started == 1); OK([[[Late new] autorelease] madeLater] == 42);
        for (int k = 0; k < 2; k++) { int v = 0; @try { v = [Broken value]; } @catch (NSException *e) { v = 2; } OK(v == 1 || v == 2); }
        Base *b = [Base new]; b->n = 5; OK([b add:1] == 6); Method m = class_getInstanceMethod([Base class], @selector(add:));
        IMP old = method_setImplementation(m, (IMP)other); OK([b add:1] == -1); method_setImplementation(m, old); OK([b add:1] == 6); [b release];
        marked(); empty_places(); once(1); long f = freed; once(2); OK(freed == f + 2);
        struct sigaction sa = {.sa_handler = fault, .sa_flags = SA_NODEFER}; sigaction(SIGSEGV, &sa, NULL); sigaction(SIGBUS, &sa, NULL);
        for (volatile int k = 0; k < 40; k++) {
            volatile int hit = 0;
            if (!sigsetjmp(back, 1)) { if (k & 1) objc_retain((id)0x6000000010ull); else if (k & 2) CFGetTypeID((CFTypeRef)0x6000000010ull); else [(id)0x6000000010ull hash]; } else hit = 1;
            OK(hit); once(k);
        }
        sa.sa_handler = tick; sa.sa_flags = SA_RESTART; sigaction(SIGALRM, &sa, NULL); struct itimerval every = {{0, 700}, {0, 700}}; setitimer(ITIMER_REAL, &every, NULL);
        pthread_t th[4]; for (long k = 0; k < 4; k++) pthread_create(&th[k], NULL, worker, (void *)k); for (int k = 0; k < 4; k++) pthread_join(th[k], NULL);
        every = (struct itimerval){{0, 0}, {0, 0}}; setitimer(ITIMER_REAL, &every, NULL); OK(ticks > 5);
    }
    printf("messages: %ld checks, %ld wrong\n", checks, wrong); return wrong != 0;
}
