/*
 * LOCAL ADDITION, part of libhao_metal.dylib: copies in the card's own memory.
 *
 * On Apple silicon there is one memory, so programs made only for it keep everything in shared buffers. A card reads those over the
 * bus, 8 to 35 times slower than its own memory. Here a shared buffer that the card only reads and that nobody changes gets a copy in
 * the card's memory, and the shaders that read it are given the copy.
 *
 * The rule that keeps this right: THE APP'S OWN BUFFER IS ALWAYS CURRENT; only a copy can be out of date. Whatever this file does not
 * know uses the buffer as before. So two things have to be noticed, both for certain:
 *  - the program writes: the pages of a buffer with a copy may only be read. The first write faults, the handler of libhao asks
 *    hao_metal_fault(), the pages are free again and the copy is out of use. macOS itself writing (read() into the buffer) does not
 *    fault but fails, so such calls are shown to hao_metal_kernel_begin() before (metal_writes.c).
 *  - the card writes: macOS says for every pipeline which buffers its functions write. A pipeline, an encoder or a way of writing not
 *    known here counts as writing; ways that cannot be followed end the copies for the buffer (never) or for the program (stop).
 *    One way stays unseen: a shader that is given `device const T *`, casts the const away and writes. macOS says "reads" there, too.
 * A program may still change a buffer between encoding and commit. So at commit all copies used by the command buffer are looked at,
 * and one that is out of date is filled again before the work goes to the card.
 * Copying costs time and memory. It starts after a buffer was read by several command buffers without a change; each change doubles
 * that number. Buffers that change all the time therefore cost next to nothing.
 * Many Intel Macs have cards with 2 to 8 GB. A quarter of the card, 512 MB at least, stays free, counted over all programs; copies take
 * half of it at most, and they are given back before the program allocates something large and when the card gets full.
 */
#include "metal_hooks.h"
#import <IOKit/IOKitLib.h>
#include <objc/runtime.h>
#include <pthread.h>
#include <sched.h>
#include <stdatomic.h>
#include <sys/mman.h>
#include <unistd.h>

enum { SMALLEST = 64 << 10, BUFFERS = 4096, SLOTS = 31, FIRST = 2, SETTLED = 2, MOST = 1024, UPLOADS = 16 };
enum { FREE, ARMING, ARMED };
#define PUBLIC __attribute__((visibility("default")))

/* ---------------------------------------------------------------- pointer -> pointer; reading takes no lock */
enum { MAP = 1 << 14 };
typedef struct { _Atomic(const void *) key; void *value; } entry;
typedef struct { entry e[MAP]; int n; } map;
#define GONE ((const void *)1)
static unsigned place(const void *k) { return (unsigned)(((uintptr_t)k >> 4) * 0x9e3779b97f4a7c15ull >> 50); }
static void *map_get(map *m, const void *k)
{
    for (unsigned i = place(k), n = 0; n < MAP; i = (i + 1) % MAP, n++) {
        const void *x = atomic_load_explicit(&m->e[i].key, memory_order_acquire);
        if (x == k) return m->e[i].value;
        if (!x) return NULL;
    }
    return NULL;
}
static void map_remove(map *m, const void *k)                      /* with the lock */
{
    for (unsigned i = place(k), n = 0; n < MAP; i = (i + 1) % MAP, n++) {
        const void *x = atomic_load(&m->e[i].key);
        if (!x) return;
        if (x != k) continue;
        m->n--;
        atomic_store(&m->e[i].key, GONE);
        if (!atomic_load(&m->e[(i + 1) % MAP].key))                /* the end of a chain: no tombs needed */
            for (; atomic_load(&m->e[i].key) == GONE; i = (i + MAP - 1) % MAP) atomic_store(&m->e[i].key, NULL);
        return;
    }
}
static bool map_put(map *m, const void *k, void *v)                /* with the lock */
{
    map_remove(m, k);
    if (m->n >= MAP / 2) return false;
    for (unsigned i = place(k);; i = (i + 1) % MAP) {
        const void *x = atomic_load(&m->e[i].key);
        if (x && x != GONE) continue;
        m->e[i].value = v; m->n++;
        atomic_store_explicit(&m->e[i].key, k, memory_order_release);
        return true;
    }
}

/* ---------------------------------------------------------------- what is known */
@interface HaoCopy : NSObject { @public id<MTLBuffer> buffer; atomic_int users; } @end      /* users: command buffers not finished */
@implementation HaoCopy
- (void)dealloc { [buffer release]; [super dealloc]; }
@end
@interface HaoToken : NSObject { @public atomic_bool done; } @end  /* a command buffer has finished, or will never run */
@implementation HaoToken
@end

typedef struct {
    _Atomic(uintptr_t) base; size_t size;                          /* the pages; base 0: this place is free */
    atomic_int state, dirty, hit, kernel, spurious;                /* may be touched by the fault handler */
    atomic_bool ready;                                             /* the copy is current as long as dirty is 0 */
    id<MTLBuffer> buffer;                                          /* not retained: its dealloc takes it out of here */
    bool never;
    int uses, need;                                                /* command buffers that read it since the last change */
    uint64_t serial, changes, last_work, upload, before[2]; /* before: the readers before last_work */
    HaoCopy *copy;
    HaoToken *writer, *sent; uint64_t sent_at;                     /* last one that writes it; last one committed that does */
} record;

typedef struct { record *r; HaoCopy *copy; uint64_t changes, at; } use;
static atomic_int ahead;                                           /* command buffers enqueued and not committed */
@interface HaoWork : NSObject {                                    /* one command buffer of the app */
    @public HaoToken *token; uint64_t serial, order; bool sent, waiting; id<MTLCommandBuffer> before; NSMutableArray *keep; use *uses; int nuses, room; record **wrote; int nwrote, wroom;
} @end
@implementation HaoWork
- (void)finish
{
    atomic_store(&token->done, true);
    for (int k = 0; k < nuses; k++) { atomic_fetch_sub(&uses[k].copy->users, 1); [uses[k].copy release]; }
    nuses = 0;
    NSMutableArray *a = keep; keep = nil; [a release];             /* may free buffers of the app: no lock here */
}
- (void)dealloc { [self finish]; if (waiting) atomic_fetch_sub(&ahead, 1); [before release]; [token release]; free(uses); free(wrote); [super dealloc]; }
@end
@interface HaoAccess : NSObject { @public uint32_t used[2], writes[2]; } @end        /* buffers of a pipeline: vertex or kernel, fragment */
@implementation HaoAccess
@end
typedef struct {
    HaoWork *work; HaoAccess *access;
    struct { id<MTLBuffer> buffer; NSUInteger offset; record *r; } slot[2][SLOTS];
    uint32_t tracked[2], copied[2], fixed[2];
    bool ours, render; uint64_t seen;
} encoder;

static pthread_mutex_t lock = PTHREAD_MUTEX_INITIALIZER;
static map buffers, encoders;
static record records[BUFFERS];
static _Atomic int top;                                            /* records in use are below */
static _Atomic uintptr_t lowest = UINTPTR_MAX, highest;
static _Atomic bool stopped;
static _Atomic uint64_t epoch;                                     /* any change that can alter a choice */
static uint64_t counter;
static id<MTLDevice> device;
static id<MTLCommandQueue> queue;
static _Atomic size_t in_copies; static size_t card, limit, reserve;
static int64_t known_free, pretended; static CFAbsoluteTime known_at, looked, full_until;
static int uploading; static _Atomic(pthread_t) filling;         /* the thread in fill(): it has the lock */
static const char work_key, access_key;
/* for the test: copies made, uses, faults, filled again at commit, buffers given up, kernel writes seen */
static _Atomic uint64_t stats[6];
PUBLIC void hao_metal_copies_stats(uint64_t out[6]) { for (int k = 0; k < 6; k++) out[k] = atomic_load(&stats[k]); }

/* ---------------------------------------------------------------- pages: nothing here takes a lock (signal handler) */
static bool freed(record *r)                                       /* the program may write again; the copy is out of use */
{
    while (atomic_load(&r->state) == ARMING) sched_yield();
    atomic_store(&r->dirty, 1); atomic_store(&r->hit, 1);
    atomic_fetch_add(&epoch, 1);
    int armed = ARMED;
    if (!atomic_compare_exchange_strong(&r->state, &armed, ARMING)) return false;
    mprotect((void *)atomic_load(&r->base), r->size, PROT_READ | PROT_WRITE);
    atomic_store(&r->state, FREE);
    return true;
}
static void protect(record *r)                                     /* with the lock */
{
    if (atomic_load(&r->dirty)) r->changes++;
    atomic_store(&r->spurious, 0);
    atomic_store(&r->state, ARMING);
    if (atomic_load(&r->kernel)) { atomic_store(&r->state, FREE); return; }
    atomic_store(&r->dirty, 0);
    if (mprotect((void *)atomic_load(&r->base), r->size, PROT_READ)) { atomic_store(&r->dirty, 1); r->never = true; atomic_store(&r->state, FREE); return; }
    atomic_store(&r->state, ARMED);
}
static record *at(uintptr_t a, size_t n)
{
    if (a >= atomic_load_explicit(&highest, memory_order_relaxed) || a + n <= atomic_load_explicit(&lowest, memory_order_relaxed)) return NULL;
    for (int k = 0, t = atomic_load(&top); k < t; k++) {
        const uintptr_t b = atomic_load_explicit(&records[k].base, memory_order_acquire);
        if (b && a < b + records[k].size && a + n > b) return &records[k];
    }
    return NULL;
}
/* A write faulted at `address`: true if it may be done again. From the signal handler. */
PUBLIC bool hao_metal_fault(uintptr_t address)
{
    record *r = at(address, 1);
    if (!r) return false;
    if (freed(r)) { atomic_fetch_add(&stats[2], 1); return true; }
    return atomic_fetch_add(&r->spurious, 1) < 10000;              /* another thread was faster */
}
/* macOS is about to write there itself; the result goes to _end */
PUBLIC int hao_metal_kernel_begin(const void *p, size_t n)
{
    record *r = n ? at((uintptr_t)p, n) : NULL;
    if (!r) return 0;
    atomic_fetch_add(&r->kernel, 1);                               /* protect() looks at this after it said ARMING */
    freed(r);
    atomic_fetch_add(&stats[5], 1);
    return (int)(r - records) + 1;
}
PUBLIC void hao_metal_kernel_end(int k) { if (k) atomic_fetch_sub(&records[k - 1].kernel, 1); }

/* ---------------------------------------------------------------- the buffers */
static void never(record *r)
{
    if (!r->never) atomic_fetch_add(&stats[4], 1);
    r->never = true;
    freed(r);
}
static void stop(void)                                             /* a way to write that cannot be followed */
{
    if (atomic_exchange(&stopped, true)) return;
    pthread_mutex_lock(&lock);
    for (int k = 0; k < top; k++) if (atomic_load(&records[k].base)) never(&records[k]);
    pthread_mutex_unlock(&lock);
}
static void forget(id b)                                           /* its dealloc begins */
{
    record *r = map_get(&buffers, b);
    if (!r) return;
    pthread_mutex_lock(&lock);
    freed(r);
    atomic_store(&r->base, 0);
    map_remove(&buffers, b);
    HaoCopy *c = r->copy; HaoToken *w = r->writer, *s = r->sent;
    if (c) in_copies -= r->size;
    r->copy = nil; r->writer = r->sent = nil; r->buffer = nil; r->serial = 0; atomic_store(&r->ready, false);
    pthread_mutex_unlock(&lock);
    [c release]; [w release]; [s release];
}
static void hook_buffer(id b);
static id tracked(id<MTLDevice> d, id<MTLBuffer> b)
{
    if (!b || d != device || atomic_load(&stopped) || b.storageMode != MTLStorageModeShared || b.length < SMALLEST || map_get(&buffers, b)) return b;
    const uintptr_t p = (uintptr_t)b.contents, page = (uintptr_t)getpagesize();
    if (!p || p % 4096) return b;
    hook_buffer(b);
    pthread_mutex_lock(&lock);
    int k = 0;
    while (k < BUFFERS && atomic_load(&records[k].base)) k++;
    if (k < BUFFERS && map_put(&buffers, b, &records[k])) {
        record *r = &records[k];
        r->size = (b.length + page - 1) / page * page;
        r->buffer = b; r->never = false; r->uses = 0; r->need = FIRST; r->serial = ++counter; r->changes = 0; r->last_work = r->before[0] = r->before[1] = 0; r->upload = 0;
        atomic_store(&r->state, FREE); atomic_store(&r->dirty, 1); atomic_store(&r->hit, 0); atomic_store(&r->kernel, 0); atomic_store(&r->ready, false);
        atomic_store_explicit(&r->base, p, memory_order_release);
        if (k >= top) atomic_store(&top, k + 1);
        if (p < lowest) atomic_store(&lowest, p);
        if (p + r->size > highest) atomic_store(&highest, p + r->size);
    }
    pthread_mutex_unlock(&lock);
    return b;
}
/* free memory of the card, for all programs together; asking takes half a millisecond */
static int64_t free_on_card(void)
{
    int64_t n = -1;
    const io_registry_entry_t e = IOServiceGetMatchingService(MACH_PORT_NULL, IORegistryEntryIDMatching(device.registryID));
    if (e) {
        NSDictionary *d = (NSDictionary *)IORegistryEntryCreateCFProperty(e, CFSTR("PerformanceStatistics"), NULL, 0);
        if ([d isKindOfClass:NSDictionary.class] && d[@"vramFreeBytes"]) n = [d[@"vramFreeBytes"] longLongValue];
        [d release]; IOObjectRelease(e);
    }
    if (n < 0) n = (int64_t)card - (int64_t)device.currentAllocatedSize;       /* a driver that does not say: this program only */
    return n - pretended;
}
static void set_card(size_t n) { card = n; limit = n / 2; reserve = MAX(n / 4, (size_t)512 << 20); known_at = 0; }
/* for the test: as if the card had only so much */
PUBLIC void hao_metal_copies_card(size_t n) { pretended = 0; const int64_t f = free_on_card(); pthread_mutex_lock(&lock); set_card(n); pretended = f - (int64_t)n; pthread_mutex_unlock(&lock); }
PUBLIC size_t hao_metal_copies_size(void) { return atomic_load(&in_copies); }
/* With the lock: copies go, the longest unused first, until `wanted` is free and `more` fits under the limit. For another buffer
 * (`newer`) only those go that were not read once while it was read three times: where all are read in turn and do not fit, those that
 * are there stay, instead of all being copied again and again. */
static bool give_back(int64_t wanted, size_t more, const record *newer)
{
#define SHORT (known_free < wanted || in_copies + more > limit)
#define MAY_GO(r) (atomic_load(&(r)->base) && (r)->copy && (!newer || ((r) != newer && (r)->last_work < newer->before[1])))
    if (newer && SHORT) {                                          /* all or nothing */
        size_t can = 0;
        for (int k = 0; k < top; k++) if (MAY_GO(&records[k])) can += records[k].size;
        if (known_free + (int64_t)can < wanted || in_copies + more > limit + can) return false;
    }
    while (SHORT) {
        record *old = NULL;
        for (int k = 0; k < top; k++) { record *r = &records[k]; if (MAY_GO(r) && (!old || r->last_work < old->last_work)) old = r; }
        if (!old) return false;
        atomic_store(&old->ready, false); old->upload = 0; old->uses = 0;
        if (!newer && old->need < MOST) old->need *= 2;
        in_copies -= old->size; known_free += (int64_t)old->size; [old->copy release]; old->copy = nil;
        atomic_fetch_add(&epoch, 1);
    }
    return true;
}
static void look(int64_t coming)                                   /* the program allocates so much now (or 0: from time to time) */
{
    const CFAbsoluteTime now = CFAbsoluteTimeGetCurrent();
    pthread_mutex_lock(&lock);
    if (now - known_at > 0.05) { known_free = free_on_card(); known_at = now; }
    if (in_copies && known_free - coming < (int64_t)reserve / 2) { give_back((int64_t)reserve + coming, 0, NULL); full_until = now + 30; }
    known_free -= coming;
    pthread_mutex_unlock(&lock);
}
static void look_sometimes(void)
{
    if (!atomic_load_explicit(&in_copies, memory_order_relaxed)) return;
    const CFAbsoluteTime now = CFAbsoluteTimeGetCurrent();
    if (now - looked < 0.25) return;
    looked = now;
    dispatch_async(dispatch_get_global_queue(QOS_CLASS_USER_INITIATED, 0), ^{ look(0); });
}
static bool room_for(const record *r)                              /* with the lock */
{
    const CFAbsoluteTime now = CFAbsoluteTimeGetCurrent();
    if (now < full_until || r->size > limit) return false;
    if (now - known_at > 0.05) { known_free = free_on_card(); known_at = now; }
    if (!give_back((int64_t)(reserve + r->size), r->size, r)) return false;
    known_free -= (int64_t)r->size;
    return true;
}
static void fill(record *r)                                        /* with the lock: a new copy, in use when it has arrived */
{
    if (uploading >= UPLOADS) return;
    if (r->copy && atomic_load(&r->copy->users)) { in_copies -= r->size; [r->copy release]; r->copy = nil; }    /* still read: another one */
    if (!r->copy) {
        if (!room_for(r)) { r->uses = 0; if (r->need < MOST) r->need *= 2; return; }
        filling = pthread_self();
        id<MTLBuffer> b = [device newBufferWithLength:r->buffer.length options:MTLResourceStorageModePrivate];
        filling = NULL;
        if (!b) { r->never = true; return; }
        r->copy = [HaoCopy new]; r->copy->buffer = b; in_copies += r->size;
    }
    @autoreleasepool {
        id<MTLCommandBuffer> c = [queue commandBuffer];
        id<MTLBlitCommandEncoder> x = [c blitCommandEncoder];
        if (!x) return;
        [x copyFromBuffer:r->buffer sourceOffset:0 toBuffer:r->copy->buffer destinationOffset:0 size:r->buffer.length];
        [x endEncoding];
        const uint64_t serial = r->serial, upload = r->upload = ++counter;
        uploading++;
        [c addCompletedHandler:^(id<MTLCommandBuffer> done) {
            pthread_mutex_lock(&lock);
            uploading--;
            if (r->serial == serial && r->upload == upload) {
                if (done.error) r->never = true;
                else if (!atomic_load(&r->dirty)) { atomic_store(&r->ready, true); atomic_fetch_add(&epoch, 1); atomic_fetch_add(&stats[0], 1); }
                r->upload = 0;
            }
            pthread_mutex_unlock(&lock);
        }];
        [c commit];
    }
}

/* ---------------------------------------------------------------- reads and writes by the card; with the lock */
static void sent_by(record *r, HaoWork *w) { if (r->sent != w->token) { [r->sent release]; r->sent = [w->token retain]; } r->sent_at = w->order; }
static void written(record *r, HaoWork *w)
{
    atomic_store(&r->ready, false); r->upload = 0; r->uses = 0;
    atomic_fetch_add(&epoch, 1);
    if (w->order) sent_by(r, w);                                   /* enqueued already: it has its place */
    if (r->writer == w->token) return;
    if (r->need < MOST) r->need *= 2;
    [r->writer release]; r->writer = [w->token retain];
    if (w->nwrote == w->wroom) w->wrote = reallocf(w->wrote, (size_t)(w->wroom = w->wroom * 2 + 8) * sizeof *w->wrote);
    w->wrote[w->nwrote++] = r;
    if (!w->keep) w->keep = [NSMutableArray new];
    [w->keep addObject:r->buffer];
}
static bool current(const record *r) { return atomic_load(&r->ready) && !atomic_load(&r->dirty) && !r->never; }
/* w reads r: the copy to read instead, or NULL */
static HaoCopy *read_by(record *r, HaoWork *w)
{
    if (r->never || w->sent || atomic_load(&ahead) || atomic_load(&stopped)) return NULL;
    if (atomic_exchange(&r->hit, 0)) { r->uses = 0; r->upload = 0; atomic_store(&r->ready, false); if (r->need < MOST) r->need *= 2; }
    if (r->last_work != w->serial) {
        r->before[1] = r->before[0]; r->before[0] = r->last_work; r->last_work = w->serial; r->uses++;
        if (r->writer && atomic_load(&r->writer->done)) { [r->writer release]; r->writer = nil; }
        if (!r->writer && !atomic_load(&r->ready) && !r->upload) {
            const int s = atomic_load(&r->state);
            if (s == FREE && r->uses >= r->need) { protect(r); r->uses = 0; }
            else if (s == ARMED && r->uses >= SETTLED && !atomic_load(&r->dirty)) fill(r);
        }
    }
    if (!current(r)) return NULL;
    for (int k = w->nuses - 1; k >= 0; k--) if (w->uses[k].r == r && w->uses[k].copy == r->copy) { w->uses[k].changes = r->changes; w->uses[k].at = ++counter; return r->copy; }
    if (w->nuses == w->room) w->uses = reallocf(w->uses, (size_t)(w->room = w->room * 2 + 8) * sizeof *w->uses);
    atomic_fetch_add(&r->copy->users, 1);
    w->uses[w->nuses++] = (use){r, [r->copy retain], r->changes, ++counter};
    if (!w->keep) w->keep = [NSMutableArray new];
    [w->keep addObject:r->buffer];
    atomic_fetch_add(&stats[1], 1);
    return r->copy;
}

/* ---------------------------------------------------------------- encoders */
static HaoWork *work_of(id c)
{
    HaoWork *w = objc_getAssociatedObject(c, &work_key);
    if (w) return w;
    w = [HaoWork new];
    w->token = [HaoToken new];
    pthread_mutex_lock(&lock); w->serial = ++counter; pthread_mutex_unlock(&lock);
    objc_setAssociatedObject(c, &work_key, w, OBJC_ASSOCIATION_RETAIN);
    [w release];
    return w;
}
static void ended(id x)
{
    encoder *e = map_get(&encoders, x);
    if (!e) return;
    pthread_mutex_lock(&lock); map_remove(&encoders, x); pthread_mutex_unlock(&lock);
    [e->work release]; [e->access release];
    free(e);
}
static id begun(id c, id x, bool render)
{
    if (!x || atomic_load(&stopped) || [(id<MTLCommandBuffer>)c commandQueue] == queue) return x;      /* ours: fill(), with the lock */
    ended(x);                                                      /* made twice: one method of the driver uses the other */
    encoder *e = calloc(1, sizeof *e);
    if (!e) return x;
    e->work = [work_of(c) retain]; e->render = render; e->seen = UINT64_MAX;
    pthread_mutex_lock(&lock);
    const bool kept = map_put(&encoders, x, e);
    pthread_mutex_unlock(&lock);
    if (!kept) { [e->work release]; free(e); }
    return x;
}
static void set_slot(id x, int stage, id<MTLBuffer> b, NSUInteger offset, NSUInteger k, bool stride)
{
    encoder *e = map_get(&encoders, x);
    record *r = b ? map_get(&buffers, b) : NULL;
    if (!e || k >= SLOTS) { if (r) { pthread_mutex_lock(&lock); never(r); pthread_mutex_unlock(&lock); } return; }
    if (e->ours) return;
    const uint32_t bit = 1u << k;
    e->tracked[stage] &= ~bit; e->copied[stage] &= ~bit; e->fixed[stage] &= ~bit;
    if (!r) return;
    e->slot[stage][k].buffer = b; e->slot[stage][k].offset = offset; e->slot[stage][k].r = r;
    e->tracked[stage] |= bit; if (stride) e->fixed[stage] |= bit;
    e->seen = UINT64_MAX;
}
static void move_slot(id x, int stage, NSUInteger offset, NSUInteger k)
{
    encoder *e = map_get(&encoders, x);
    if (e && k < SLOTS) e->slot[stage][k].offset = offset;
}
static void bind(id x, encoder *e, int stage, int k, id<MTLBuffer> b)
{
    e->ours = true;
    if (!e->render) [(id<MTLComputeCommandEncoder>)x setBuffer:b offset:e->slot[stage][k].offset atIndex:(NSUInteger)k];
    else if (!stage) [(id<MTLRenderCommandEncoder>)x setVertexBuffer:b offset:e->slot[stage][k].offset atIndex:(NSUInteger)k];
    else [(id<MTLRenderCommandEncoder>)x setFragmentBuffer:b offset:e->slot[stage][k].offset atIndex:(NSUInteger)k];
    e->ours = false;
}
/* Before a dispatch or a draw: each slot gets the buffer or its copy. */
static void choose(id x)
{
    encoder *e = map_get(&encoders, x);
    if (!e || !(e->tracked[0] | e->tracked[1])) return;
    const uint64_t now = atomic_load(&epoch);
    if (e->seen == now) return;
    pthread_mutex_lock(&lock);
    bool wrote = false;
    for (int s = 0; s < 2; s++)
        for (uint32_t m = e->tracked[s] & (e->access ? e->access->writes[s] : ~0u); m; m &= m - 1) { written(e->slot[s][__builtin_ctz(m)].r, e->work); wrote = true; }
    for (int s = 0; s < 2; s++)
        for (uint32_t m = e->tracked[s]; m; m &= m - 1) {
            const int k = __builtin_ctz(m); const uint32_t bit = 1u << k;
            const bool reads = e->access && e->access->used[s] & bit && !(e->access->writes[s] & bit);
            HaoCopy *c = reads ? read_by(e->slot[s][k].r, e->work) : NULL;
            if (e->fixed[s] & bit) c = NULL;
            if (c) { bind(x, e, s, k, c->buffer); e->copied[s] |= bit; }
            else if (e->copied[s] & bit) { bind(x, e, s, k, e->slot[s][k].buffer); e->copied[s] &= ~bit; }
        }
    e->seen = wrote ? UINT64_MAX : now;                            /* one that writes says so each time */
    pthread_mutex_unlock(&lock);
}
static void writes_to(id x, id b);
static void gives_up(id b);
/* A buffer a shader reaches through another buffer: the copy would never be used there, and not every program says that it writes. */
static void reached(id x, id b, NSUInteger usage) { if (usage & MTLResourceUsageWrite) writes_to(x, b); gives_up(b); }
static id<MTLBuffer> indices(id x, id<MTLBuffer> b)
{
    record *r = map_get(&buffers, b);
    encoder *e = r ? map_get(&encoders, x) : NULL;
    if (!e) return b;
    pthread_mutex_lock(&lock);
    HaoCopy *c = read_by(r, e->work);
    pthread_mutex_unlock(&lock);
    return c ? c->buffer : b;
}
static void writes_to(id x, id b)                                  /* by a command other than a shader */
{
    record *r = b ? map_get(&buffers, b) : NULL;
    if (!r) return;
    encoder *e = map_get(&encoders, x);
    pthread_mutex_lock(&lock);
    if (e) written(r, e->work); else never(r);
    pthread_mutex_unlock(&lock);
}
static void gives_up(id b)
{
    record *r = b ? map_get(&buffers, b) : NULL;
    if (r) { pthread_mutex_lock(&lock); never(r); pthread_mutex_unlock(&lock); }
}

/* ---------------------------------------------------------------- the way to the card */
/* c gets its place in the queue: before its commit, or at it. What fills copies again goes directly before it. */
static void ordered(id<MTLCommandBuffer> c, HaoWork *w, bool early)
{
    if (w->order) return;
    if (early && w->nuses) { w->before = [[c.commandQueue commandBuffer] retain]; [w->before enqueue]; }
    pthread_mutex_lock(&lock);
    w->order = ++counter; w->sent = true;
    for (int k = 0; k < w->nwrote; k++) sent_by(w->wrote[k], w);
    pthread_mutex_unlock(&lock);
    if (early) { w->waiting = true; atomic_fetch_add(&ahead, 1); atomic_fetch_add(&epoch, 1); }
}
static void before_enqueue(id c) { if (!atomic_load(&stopped)) @autoreleasepool { ordered(c, work_of(c), true); } }
static void before_commit(id<MTLCommandBuffer> c)
{
    HaoWork *w = objc_getAssociatedObject(c, &work_key);
    if (!w) return;
    ordered(c, w, false);
    const bool behind = atomic_load(&ahead) > (w->waiting ? 1 : 0);            /* one before it may still get commands: fill all again */
    if (w->waiting) { w->waiting = false; atomic_fetch_sub(&ahead, 1); }
    if (!w->nuses && !w->nwrote) { [w->before commit]; return; }
    use *old = NULL; int n = 0; HaoToken **wait = NULL;
    pthread_mutex_lock(&lock);
    for (int k = 0; k < w->nuses; k++) {
        const use u = w->uses[k]; record *r = u.r;
        const bool card = r->sent && r->sent != w->token && r->sent_at > u.at && r->sent_at < w->order;
        if (!behind && ((current(r) && r->copy == u.copy) || (!card && !atomic_load(&r->dirty) && r->changes == u.changes))) continue;
        if (!old) { old = calloc((size_t)w->nuses, sizeof *old); wait = calloc((size_t)w->nuses, sizeof *wait); }
        old[n] = u; wait[n++] = card && r->buffer.hazardTrackingMode == MTLHazardTrackingModeUntracked ? [r->sent retain] : nil;
    }
    w->nwrote = 0;
    pthread_mutex_unlock(&lock);
    if (n) @autoreleasepool {
        for (int k = 0; k < n; k++) {                              /* Metal keeps no order for these */
            for (int t = 0; wait[k] && !atomic_load(&wait[k]->done) && t < 20000; t++) usleep(100);
            [wait[k] release];
        }
        id<MTLCommandBuffer> f = w->before ?: [c.commandQueue commandBuffer];
        id<MTLBlitCommandEncoder> x = [f blitCommandEncoder];
        for (int k = 0; k < n; k++) [x copyFromBuffer:old[k].r->buffer sourceOffset:0 toBuffer:old[k].copy->buffer destinationOffset:0 size:old[k].copy->buffer.length];
        [x endEncoding]; [f commit];
        atomic_fetch_add(&stats[3], (uint64_t)n);
    } else [w->before commit];
    free(old); free(wait);
    [c addCompletedHandler:^(id<MTLCommandBuffer> done) { (void)done; [w finish]; }];
}

/* ---------------------------------------------------------------- the methods */
static id accessed(id state, NSArray<id<MTLBinding>> *first, NSArray<id<MTLBinding>> *second)
{
    if (!state || (!first && !second)) return state;
    HaoAccess *a = [HaoAccess new];
    for (int s = 0; s < 2; s++)
        for (id<MTLBinding> b in s ? second : first) {
            if (b.type != MTLBindingTypeBuffer || b.index >= SLOTS) continue;
            if (b.used) a->used[s] |= 1u << b.index;
            if (b.access != MTLBindingAccessReadOnly) a->writes[s] |= 1u << b.index;
        }
    objc_setAssociatedObject(state, &access_key, a, OBJC_ASSOCIATION_RETAIN);
    [a release];
    return state;
}
static id drawn(id state, MTLRenderPipelineReflection *r) { return r.vertexBindings ? accessed(state, r.vertexBindings, r.fragmentBindings ?: @[]) : state; }

typedef NSUInteger N; typedef id<MTLBuffer> B; typedef MTLPrimitiveType PT; typedef MTLIndexType IT; typedef MTLSize Z; typedef MTLOrigin O; typedef NSRange R;
typedef const id *Bs; typedef const NSUInteger *Ns;
/* the methods of a class have been replaced already: asked for every encoder, so it must be quick */
static bool again(_Atomic(Class) *last, id x) { const Class c = object_getClass(x); return atomic_exchange_explicit(last, c, memory_order_relaxed) == c; }
#define ONCE static _Atomic(Class) last; if (again(&last, x)) return
/* RESULT method(params): `first` before it, then the method */
#define V(sel_, params, cast, args, first) { const SEL sel = @selector(sel_); hao_metal_hook("copies", x, sel, ^id(IMP was) { return [[^ params { first; ((void (*) cast)was) args; } copy] autorelease]; }); }
static void hook_common(id x)
{
    V(endEncoding, (id s), (id, SEL), (s, sel), ended(s))
    V(useResource:usage:, (id s, id r, N u), (id, SEL, id, N), (s, sel, r, u), reached(s, r, u))
    V(useResources:count:usage:, (id s, Bs r, N n, N u), (id, SEL, Bs, N, N), (s, sel, r, n, u), for (N k = 0; k < n; k++) reached(s, r[k], u))
}
static void hook_compute(id x)
{
    ONCE;
    hook_common(x);
    V(setBuffer:offset:atIndex:, (id s, B b, N o, N k), (id, SEL, id, N, N), (s, sel, b, o, k), set_slot(s, 0, b, o, k, false))
    V(setBuffer:offset:attributeStride:atIndex:, (id s, B b, N o, N t, N k), (id, SEL, id, N, N, N), (s, sel, b, o, t, k), set_slot(s, 0, b, o, k, true))
    V(setBuffers:offsets:withRange:, (id s, Bs b, Ns o, R r), (id, SEL, Bs, Ns, R), (s, sel, b, o, r), for (N k = 0; k < r.length; k++) set_slot(s, 0, b[k], o[k], r.location + k, false))
    V(setBuffers:offsets:attributeStrides:withRange:, (id s, Bs b, Ns o, Ns t, R r), (id, SEL, Bs, Ns, Ns, R), (s, sel, b, o, t, r), for (N k = 0; k < r.length; k++) set_slot(s, 0, b[k], o[k], r.location + k, true))
    V(setBufferOffset:atIndex:, (id s, N o, N k), (id, SEL, N, N), (s, sel, o, k), move_slot(s, 0, o, k))
    V(setBufferOffset:attributeStride:atIndex:, (id s, N o, N t, N k), (id, SEL, N, N, N), (s, sel, o, t, k), move_slot(s, 0, o, k))
    V(setBytes:length:atIndex:, (id s, const void *p, N n, N k), (id, SEL, const void *, N, N), (s, sel, p, n, k), set_slot(s, 0, nil, 0, k, false))
    V(setBytes:length:attributeStride:atIndex:, (id s, const void *p, N n, N t, N k), (id, SEL, const void *, N, N, N), (s, sel, p, n, t, k), set_slot(s, 0, nil, 0, k, false))
    V(setComputePipelineState:, (id s, id p), (id, SEL, id), (s, sel, p), encoder *e = map_get(&encoders, s);
      if (e) { [e->access release]; e->access = [objc_getAssociatedObject(p, &access_key) retain]; e->seen = UINT64_MAX; })
    V(dispatchThreadgroups:threadsPerThreadgroup:, (id s, Z a, Z b), (id, SEL, Z, Z), (s, sel, a, b), choose(s))
    V(dispatchThreads:threadsPerThreadgroup:, (id s, Z a, Z b), (id, SEL, Z, Z), (s, sel, a, b), choose(s))
    V(dispatchThreadgroupsWithIndirectBuffer:indirectBufferOffset:threadsPerThreadgroup:, (id s, B b, N o, Z z), (id, SEL, id, N, Z), (s, sel, b, o, z), choose(s))
}
static void hook_blit(id x)
{
    ONCE;
    hook_common(x);
    V(copyFromBuffer:sourceOffset:toBuffer:destinationOffset:size:, (id s, B a, N ao, B b, N bo, N n), (id, SEL, id, N, id, N, N), (s, sel, a, ao, b, bo, n), writes_to(s, b))
    V(copyFromTexture:sourceSlice:sourceLevel:sourceOrigin:sourceSize:toBuffer:destinationOffset:destinationBytesPerRow:destinationBytesPerImage:,
      (id s, id t, N a, N l, O o, Z z, B b, N bo, N br, N bi), (id, SEL, id, N, N, O, Z, id, N, N, N), (s, sel, t, a, l, o, z, b, bo, br, bi), writes_to(s, b))
    V(copyFromTexture:sourceSlice:sourceLevel:sourceOrigin:sourceSize:toBuffer:destinationOffset:destinationBytesPerRow:destinationBytesPerImage:options:,
      (id s, id t, N a, N l, O o, Z z, B b, N bo, N br, N bi, N q), (id, SEL, id, N, N, O, Z, id, N, N, N, N), (s, sel, t, a, l, o, z, b, bo, br, bi, q), writes_to(s, b))
    V(fillBuffer:range:value:, (id s, B b, R r, uint8_t v), (id, SEL, id, R, uint8_t), (s, sel, b, r, v), writes_to(s, b))
    { const SEL sel = NSSelectorFromString(@"fillBuffer:range:pattern4:");
      hao_metal_hook("copies", x, sel, ^id(IMP was) { return [[^(id s, B b, R r, uint32_t v) { writes_to(s, b); ((void (*)(id, SEL, id, R, uint32_t))was)(s, sel, b, r, v); } copy] autorelease]; }); }
    V(resolveCounters:inRange:destinationBuffer:destinationOffset:, (id s, id c, R r, B b, N o), (id, SEL, id, R, id, N), (s, sel, c, r, b, o), writes_to(s, b))
    V(getTextureAccessCounters:region:mipLevel:slice:resetCounters:countersBuffer:countersBufferOffset:, (id s, id t, MTLRegion g, N m, N l, BOOL z, B b, N o),
      (id, SEL, id, MTLRegion, N, N, BOOL, id, N), (s, sel, t, g, m, l, z, b, o), writes_to(s, b))
}
static void hook_render(id x)
{
    ONCE;
    hook_common(x);
#define STAGE(n, set, sets, move, bytes) \
    V(set:offset:atIndex:, (id s, B b, N o, N k), (id, SEL, id, N, N), (s, sel, b, o, k), set_slot(s, n, b, o, k, false)) \
    V(sets:offsets:withRange:, (id s, Bs b, Ns o, R r), (id, SEL, Bs, Ns, R), (s, sel, b, o, r), for (N k = 0; k < r.length; k++) set_slot(s, n, b[k], o[k], r.location + k, false)) \
    V(move:atIndex:, (id s, N o, N k), (id, SEL, N, N), (s, sel, o, k), move_slot(s, n, o, k)) \
    V(bytes:length:atIndex:, (id s, const void *p, N l, N k), (id, SEL, const void *, N, N), (s, sel, p, l, k), set_slot(s, n, nil, 0, k, false))
    STAGE(0, setVertexBuffer, setVertexBuffers, setVertexBufferOffset, setVertexBytes)
    STAGE(1, setFragmentBuffer, setFragmentBuffers, setFragmentBufferOffset, setFragmentBytes)
    V(setVertexBuffer:offset:attributeStride:atIndex:, (id s, B b, N o, N t, N k), (id, SEL, id, N, N, N), (s, sel, b, o, t, k), set_slot(s, 0, b, o, k, true))
    V(setVertexBuffers:offsets:attributeStrides:withRange:, (id s, Bs b, Ns o, Ns t, R r), (id, SEL, Bs, Ns, Ns, R), (s, sel, b, o, t, r), for (N k = 0; k < r.length; k++) set_slot(s, 0, b[k], o[k], r.location + k, true))
    V(setVertexBufferOffset:attributeStride:atIndex:, (id s, N o, N t, N k), (id, SEL, N, N, N), (s, sel, o, t, k), move_slot(s, 0, o, k))
    V(setVertexBytes:length:attributeStride:atIndex:, (id s, const void *p, N n, N t, N k), (id, SEL, const void *, N, N, N), (s, sel, p, n, t, k), set_slot(s, 0, nil, 0, k, false))
    /* stages not followed: such a buffer keeps no copy */
#define OTHER(set, sets) \
    V(set:offset:atIndex:, (id s, B b, N o, N k), (id, SEL, id, N, N), (s, sel, b, o, k), gives_up(b)) \
    V(sets:offsets:withRange:, (id s, Bs b, Ns o, R r), (id, SEL, Bs, Ns, R), (s, sel, b, o, r), for (N k = 0; k < r.length; k++) gives_up(b[k]))
    OTHER(setTileBuffer, setTileBuffers) OTHER(setObjectBuffer, setObjectBuffers) OTHER(setMeshBuffer, setMeshBuffers)
    V(setRenderPipelineState:, (id s, id p), (id, SEL, id), (s, sel, p), encoder *e = map_get(&encoders, s);
      if (e) { [e->access release]; e->access = [objc_getAssociatedObject(p, &access_key) retain]; e->seen = UINT64_MAX; })
    V(useResource:usage:stages:, (id s, id r, N u, N g), (id, SEL, id, N, N), (s, sel, r, u, g), reached(s, r, u))
    V(useResources:count:usage:stages:, (id s, Bs r, N n, N u, N g), (id, SEL, Bs, N, N, N), (s, sel, r, n, u, g), for (N k = 0; k < n; k++) reached(s, r[k], u))
    V(drawPrimitives:vertexStart:vertexCount:, (id s, PT p, N a, N b), (id, SEL, PT, N, N), (s, sel, p, a, b), choose(s))
    V(drawPrimitives:vertexStart:vertexCount:instanceCount:, (id s, PT p, N a, N b, N c), (id, SEL, PT, N, N, N), (s, sel, p, a, b, c), choose(s))
    V(drawPrimitives:vertexStart:vertexCount:instanceCount:baseInstance:, (id s, PT p, N a, N b, N c, N d), (id, SEL, PT, N, N, N, N), (s, sel, p, a, b, c, d), choose(s))
    V(drawPrimitives:indirectBuffer:indirectBufferOffset:, (id s, PT p, B f, N a), (id, SEL, PT, id, N), (s, sel, p, f, a), choose(s))
    V(drawIndexedPrimitives:indexCount:indexType:indexBuffer:indexBufferOffset:, (id s, PT p, N a, IT t, B f, N b), (id, SEL, PT, N, IT, id, N), (s, sel, p, a, t, f, b), choose(s); f = indices(s, f))
    V(drawIndexedPrimitives:indexCount:indexType:indexBuffer:indexBufferOffset:instanceCount:, (id s, PT p, N a, IT t, B f, N b, N c), (id, SEL, PT, N, IT, id, N, N), (s, sel, p, a, t, f, b, c), choose(s); f = indices(s, f))
    V(drawIndexedPrimitives:indexCount:indexType:indexBuffer:indexBufferOffset:instanceCount:baseVertex:baseInstance:, (id s, PT p, N a, IT t, B f, N b, N c, NSInteger v, N d),
      (id, SEL, PT, N, IT, id, N, N, NSInteger, N), (s, sel, p, a, t, f, b, c, v, d), choose(s); f = indices(s, f))
    V(drawIndexedPrimitives:indexType:indexBuffer:indexBufferOffset:indirectBuffer:indirectBufferOffset:, (id s, PT p, IT t, B f, N a, B g, N b), (id, SEL, PT, IT, id, N, id, N), (s, sel, p, t, f, a, g, b), choose(s); f = indices(s, f))
    V(drawPatches:patchStart:patchCount:patchIndexBuffer:patchIndexBufferOffset:instanceCount:baseInstance:, (id s, N a, N b, N c, B f, N d, N g, N h), (id, SEL, N, N, N, id, N, N, N), (s, sel, a, b, c, f, d, g, h), choose(s))
    V(drawPatches:patchIndexBuffer:patchIndexBufferOffset:indirectBuffer:indirectBufferOffset:, (id s, N a, B f, N b, B g, N c), (id, SEL, N, id, N, id, N), (s, sel, a, f, b, g, c), choose(s))
    V(drawIndexedPatches:patchStart:patchCount:patchIndexBuffer:patchIndexBufferOffset:controlPointIndexBuffer:controlPointIndexBufferOffset:instanceCount:baseInstance:,
      (id s, N a, N b, N c, B f, N d, B g, N h, N i, N j), (id, SEL, N, N, N, id, N, id, N, N, N), (s, sel, a, b, c, f, d, g, h, i, j), choose(s))
    V(drawIndexedPatches:patchIndexBuffer:patchIndexBufferOffset:controlPointIndexBuffer:controlPointIndexBufferOffset:indirectBuffer:indirectBufferOffset:,
      (id s, N a, B f, N b, B g, N c, B h, N d), (id, SEL, N, id, N, id, N, id, N), (s, sel, a, f, b, g, c, h, d), choose(s))
    V(drawMeshThreadgroups:threadsPerObjectThreadgroup:threadsPerMeshThreadgroup:, (id s, Z a, Z b, Z c), (id, SEL, Z, Z, Z), (s, sel, a, b, c), choose(s))
    V(drawMeshThreads:threadsPerObjectThreadgroup:threadsPerMeshThreadgroup:, (id s, Z a, Z b, Z c), (id, SEL, Z, Z, Z), (s, sel, a, b, c), choose(s))
    V(drawMeshThreadgroupsWithIndirectBuffer:indirectBufferOffset:threadsPerObjectThreadgroup:threadsPerMeshThreadgroup:, (id s, B f, N o, Z b, Z c), (id, SEL, id, N, Z, Z), (s, sel, f, o, b, c), choose(s))
    V(dispatchThreadsPerTile:, (id s, Z a), (id, SEL, Z), (s, sel, a), choose(s))
}
/* about, and rather too much; asking Metal for it is not allowed with every kind of texture */
static size_t size_of(MTLTextureDescriptor *t) { return t.width * t.height * t.depth * t.arrayLength * MAX(t.sampleCount, 1) * (t.textureType >= MTLTextureTypeCube && t.textureType <= MTLTextureTypeCubeArray ? 6 : 1) * 8; }
static void hook_buffer(id x)
{
    static _Atomic(Class) last;
    if (atomic_load(&last) == object_getClass(x)) return;
    V(dealloc, (__unsafe_unretained id s), (__unsafe_unretained id, SEL), (s, sel), forget(s))
#define GIVES(sel_, params, cast, args, first, result) { const SEL sel = @selector(sel_); hao_metal_hook("copies", x, sel, ^id(IMP was) { return [[^result params { first; return ((result (*) cast)was) args; } copy] autorelease]; }); }
    GIVES(gpuAddress, (id s), (id, SEL), (s, sel), gives_up(s), uint64_t)              /* a shader can write there without a word */
    GIVES(newTextureWithDescriptor:offset:bytesPerRow:, (id s, id d, N o, N b), (id, SEL, id, N, N), (s, sel, d, o, b), gives_up(s), id)
    GIVES(newRemoteBufferViewForDevice:, (id s, id d), (id, SEL, id), (s, sel, d), gives_up(s), id)
    GIVES(setPurgeableState:, (id s, N p), (id, SEL, N), (s, sel, p), if (p != MTLPurgeableStateKeepCurrent && p != MTLPurgeableStateNonVolatile) gives_up(s), N)
    atomic_store(&last, object_getClass(x));
}
#define MAKES(sel_, params, cast, args, how) { const SEL sel = @selector(sel_); hao_metal_hook("copies", x, sel, ^id(IMP was) { return [[^id params { \
        id made = ((id (*) cast)was) args; how; return made; } copy] autorelease]; }); }
static void hook_parallel(id x) { MAKES(renderCommandEncoder, (id s), (id, SEL), (s, sel), if (made) hook_render(made)) }
static void hook_work(id x)
{
#define COMPUTE if (made) { hook_compute(made); begun(s, made, false); }
#define BLIT if (made) { hook_blit(made); begun(s, made, false); }
#define RENDER if (made) { hook_render(made); begun(s, made, true); }
    MAKES(computeCommandEncoder, (id s), (id, SEL), (s, sel), COMPUTE)
    MAKES(computeCommandEncoderWithDispatchType:, (id s, N t), (id, SEL, N), (s, sel, t), COMPUTE)
    MAKES(computeCommandEncoderWithDescriptor:, (id s, id d), (id, SEL, id), (s, sel, d), COMPUTE)
    MAKES(blitCommandEncoder, (id s), (id, SEL), (s, sel), BLIT)
    MAKES(blitCommandEncoderWithDescriptor:, (id s, id d), (id, SEL, id), (s, sel, d), BLIT)
    MAKES(renderCommandEncoderWithDescriptor:, (id s, id d), (id, SEL, id), (s, sel, d), RENDER)
    /* several threads draw: not followed, so what their encoders are given keeps no copy (set_slot) */
    MAKES(parallelRenderCommandEncoderWithDescriptor:, (id s, id d), (id, SEL, id), (s, sel, d), if (made) hook_parallel(made))
    MAKES(accelerationStructureCommandEncoder, (id s), (id, SEL), (s, sel), stop())
    MAKES(accelerationStructureCommandEncoderWithDescriptor:, (id s, id d), (id, SEL, id), (s, sel, d), stop())
    V(enqueue, (id s), (id, SEL), (s, sel), before_enqueue(s))
    for (NSString *n in @[@"commit", @"commitAndHold", @"commitAndReset", @"commitAndWaitUntilSubmitted"]) {
        const SEL sel = NSSelectorFromString(n);
        hao_metal_hook("copies", x, sel, ^id(IMP was) { return [[^(id s) { look_sometimes(); before_commit(s); return ((uintptr_t (*)(id, SEL))was)(s, sel); } copy] autorelease]; });
    }
    /* The program may write after the commit and then let the card go on. */
#define WAITS if ([v conformsToProtocol:@protocol(MTLSharedEvent)]) stop()
    V(encodeWaitForEvent:value:, (id s, id v, uint64_t n), (id, SEL, id, uint64_t), (s, sel, v, n), WAITS)
    { const SEL sel = NSSelectorFromString(@"encodeWaitForEvent:value:timeout:");
      hao_metal_hook("copies", x, sel, ^id(IMP was) { return [[^(id s, id v, uint64_t n, uint32_t t) { WAITS; ((void (*)(id, SEL, id, uint64_t, uint32_t))was)(s, sel, v, n, t); } copy] autorelease]; }); }
}
/* macOS gives a forked child none of these buffers, and the lock may be held by a thread it does not have: nothing is followed there. */
static void in_child(void)
{
    lock = (pthread_mutex_t)PTHREAD_MUTEX_INITIALIZER;
    atomic_store(&stopped, true);
    for (int k = 0, t = atomic_load(&top); k < t; k++) { records[k].never = true; atomic_store(&records[k].base, 0); }
}
void hao_metal_copies(id<MTLDevice> x)
{
    if (x.hasUnifiedMemory) return;
    static dispatch_once_t once;
    dispatch_once(&once, ^{
        device = [x retain]; queue = [x newCommandQueue];
        set_card((size_t)x.recommendedMaxWorkingSetSize);
        id<MTLCommandQueue> q = [x newCommandQueue];
        id<MTLCommandBuffer> c = [q commandBuffer];
        if (c && queue) hook_work(c); else atomic_store(&stopped, true);
        [q release];
        pthread_atfork(NULL, NULL, in_child);
    });
    if (x != device || atomic_load(&stopped)) return;
    /* large things of the program itself in the card's memory: copies make room before */
#define LARGE(n) if (atomic_load(&in_copies) && atomic_load(&filling) != pthread_self() && (n) >= 16 << 20) look((int64_t)(n))
#define MAKES_AFTER(sel_, params, cast, args, first, how) { const SEL sel = @selector(sel_); hao_metal_hook("copies", x, sel, ^id(IMP was) { return [[^id params { \
        first; id made = ((id (*) cast)was) args; how; return made; } copy] autorelease]; }); }
    MAKES_AFTER(newBufferWithLength:options:, (id s, N n, N o), (id, SEL, N, N), (s, sel, n, o), if (o & MTLResourceStorageModeMask) LARGE(n), made = tracked(s, made))
    MAKES_AFTER(newTextureWithDescriptor:, (id s, MTLTextureDescriptor *t), (id, SEL, id), (s, sel, t), LARGE(size_of(t)), (void)0)
    MAKES_AFTER(newHeapWithDescriptor:, (id s, MTLHeapDescriptor *h), (id, SEL, id), (s, sel, h), LARGE(h.size), (void)0)
    MAKES(newBufferWithBytes:length:options:, (id s, const void *p, N n, N o), (id, SEL, const void *, N, N), (s, sel, p, n, o), made = tracked(s, made))
    for (NSString *n in @[@"newIndirectCommandBufferWithDescriptor:maxCommandCount:options:", @"newIOCommandQueueWithDescriptor:error:", @"newResidencySetWithDescriptor:error:",
                          @"newMTL4CommandQueue", @"newMTL4CommandQueueWithDescriptor:error:"]) {
        const SEL sel = NSSelectorFromString(n);
        hao_metal_hook("copies", x, sel, ^id(IMP was) { return [[^id(id s, void *a, void *b, void *c) { stop(); return ((id (*)(id, SEL, void *, void *, void *))was)(s, sel, a, b, c); } copy] autorelease]; });
    }
    /* Every pipeline is asked which buffers it writes; macOS knows that already (no cost could be measured). */
#define ASK (MTLPipelineOptionBindingInfo)
    typedef MTLComputePipelineReflection *CR; typedef MTLRenderPipelineReflection *RR; typedef NSError **ER;
    const SEL cf = @selector(newComputePipelineStateWithFunction:options:reflection:error:), cd = @selector(newComputePipelineStateWithDescriptor:options:reflection:error:),
              rd = @selector(newRenderPipelineStateWithDescriptor:options:reflection:error:);
    for (int k = 0; k < 2; k++) {
        const SEL sel = k ? cd : cf;
        hao_metal_hook("copies", x, sel, ^id(IMP was) { return [[^id(id s, id f, N o, CR *out, ER e) {
            CR r = nil;
            id p = ((id (*)(id, SEL, id, N, CR *, ER))was)(s, sel, f, o | ASK, &r, e);
            if (out) *out = r;
            return accessed(p, r.bindings, nil);
        } copy] autorelease]; });
    }
    hao_metal_hook("copies", x, rd, ^id(IMP was) { return [[^id(id s, id f, N o, RR *out, ER e) {
        RR r = nil;
        id p = ((id (*)(id, SEL, id, N, RR *, ER))was)(s, rd, f, o | ASK, &r, e);
        if (out) *out = r;
        return drawn(p, r);
    } copy] autorelease]; });
    /* the short forms take the way of the long ones */
    hao_metal_hook("copies", x, @selector(newComputePipelineStateWithFunction:error:), ^id(IMP was) { (void)was; return [[^id(id s, id f, ER e) {
        return [(id<MTLDevice>)s newComputePipelineStateWithFunction:f options:0 reflection:NULL error:e]; } copy] autorelease]; });
    hao_metal_hook("copies", x, @selector(newRenderPipelineStateWithDescriptor:error:), ^id(IMP was) { (void)was; return [[^id(id s, id f, ER e) {
        return [(id<MTLDevice>)s newRenderPipelineStateWithDescriptor:f options:0 reflection:NULL error:e]; } copy] autorelease]; });
    for (int k = 0; k < 2; k++) {
        const SEL sel = k ? @selector(newComputePipelineStateWithDescriptor:options:completionHandler:) : @selector(newComputePipelineStateWithFunction:options:completionHandler:);
        hao_metal_hook("copies", x, sel, ^id(IMP was) { return [[^(id s, id f, N o, MTLNewComputePipelineStateWithReflectionCompletionHandler done) {
            ((void (*)(id, SEL, id, N, id))was)(s, sel, f, o | ASK, ^(id p, CR r, NSError *e) { done(accessed(p, r.bindings, nil), r, e); });
        } copy] autorelease]; });
    }
    hao_metal_hook("copies", x, @selector(newComputePipelineStateWithFunction:completionHandler:), ^id(IMP was) { (void)was; return [[^(id s, id f, MTLNewComputePipelineStateCompletionHandler done) {
        [(id<MTLDevice>)s newComputePipelineStateWithFunction:f options:0 completionHandler:^(id p, CR r, NSError *e) { (void)r; done(p, e); }]; } copy] autorelease]; });
    hao_metal_hook("copies", x, @selector(newRenderPipelineStateWithDescriptor:options:completionHandler:), ^id(IMP was) { return [[^(id s, id f, N o, MTLNewRenderPipelineStateWithReflectionCompletionHandler done) {
        ((void (*)(id, SEL, id, N, id))was)(s, @selector(newRenderPipelineStateWithDescriptor:options:completionHandler:), f, o | ASK, ^(id p, RR r, NSError *e) { done(drawn(p, r), r, e); });
    } copy] autorelease]; });
    hao_metal_hook("copies", x, @selector(newRenderPipelineStateWithDescriptor:completionHandler:), ^id(IMP was) { (void)was; return [[^(id s, id f, MTLNewRenderPipelineStateCompletionHandler done) {
        [(id<MTLDevice>)s newRenderPipelineStateWithDescriptor:f options:0 completionHandler:^(id p, RR r, NSError *e) { (void)r; done(p, e); }]; } copy] autorelease]; });
}
