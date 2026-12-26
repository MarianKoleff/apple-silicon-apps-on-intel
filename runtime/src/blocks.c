/*
 * hao — native entry points for guest blocks.
 *
 * A block literal is { isa, flags, reserved, invoke, descriptor, ... };
 * its descriptor is { reserved, size, [copy, dispose,] [signature, layout] }
 * (libclosure Block_private.h). Native code (libdispatch, libxpc,
 * libclosure's _Block_copy/_Block_release) calls invoke, copy and dispose
 * directly. For a guest block those are arm64 functions on non-executable
 * pages, so every such call faulted into the translator. Before a guest
 * block reaches native code, hao points invoke (with a signature thunk when
 * the block's signature needs marshalling) and the copy/dispose helpers at
 * x86 thunks. Heap copies made by native _Block_copy inherit them. Guest
 * code that calls a patched invoke itself lands on a thunk, which the
 * dispatcher maps back to the guest function (hao_guest_of_entry).
 *
 * __block variables work the same way: a byref structure { isa (0, or 1
 * for __weak), forwarding, flags, size, keep, destroy, ... } reaches native
 * _Block_object_assign on the guest stack (forwarding == itself); its
 * keep/destroy helpers get thunks there and the heap copy inherits them.
 *
 * Covered: blocks and byrefs passed in x0-x7 or the first stack argument
 * slots to native functions (blocks also to native methods), on the guest
 * stack or in guest data; blocks also inside writable heap storage (Swift
 * async frames included), and every global block of a guest image at load
 * time. A block or byref that reaches native code another way (inside a
 * structure, or as a heap copy native code made from such a block) faults
 * once per helper: the fault path recognises it by its first argument and
 * prepares it (hao_blocks_heal). Not covered: copy/dispose of blocks with
 * small (relative) descriptors.
 */
#include <immintrin.h>
#include "hao/runtime.h"
#include "hao/bridge.h"
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <mach-o/loader.h>
#include <mach/mach.h>
#include <mach/mach_vm.h>

extern void *_NSConcreteStackBlock[32];
extern void *_NSConcreteGlobalBlock[32];
extern void *_NSConcreteMallocBlock[32];

enum {
    BLOCK_SMALL_DESCRIPTOR = 1 << 22,
    BLOCK_HAS_COPY_DISPOSE = 1 << 25,
    BLOCK_IS_GLOBAL        = 1 << 28,
    BLOCK_HAS_SIGNATURE    = 1 << 30,
    BLOCK_BYREF_HAS_COPY_DISPOSE = 1 << 25,
};

static uint64_t st_invokes, st_helpers, st_global, st_byref, st_healed;

/* Off with HAO_NO_BLOCK_THUNKS=1 in an ordinary process's environment, or,
 * in a HAO_TEST_SWITCHES build, with the boot argument
 * hao_no_block_thunks=1 (every translated process reads it, so a whole
 * boot, PID 1 included, can be bisected). */
static bool enabled(void)
{
    return !hao_opt.no_block_thunks;
}

/* [a, a+n) lies inside one mapped segment of a guest image. LOCAL FIX: not only between the image's first
 * and last byte: segments may lie apart (Bun links them so), the space between them is reserved without
 * access, and an argument that merely holds such an address was read there (SIGBUS). */
static bool in_guest_image(uint64_t a, uint64_t n)
{
    hao_image *im = hao_image_for_addr(a);
    if (!im || hao_image_extent(im, a) - a < n) return false;
    if (!im->n_identity_ranges) return true;
    for (uint32_t k = 0; k < im->n_identity_ranges; k++)
        if (a >= im->identity_ranges[k][0] && a < im->identity_ranges[k][1]) return im->identity_ranges[k][1] - a >= n;
    return false;
}

/* [a, a+n) lies inside this thread's guest stack (no wrap-around for a near 2^64) */
static bool on_guest_stack(const hao_thread *t, uint64_t a, uint64_t n)
{
    uint64_t lo = (uint64_t)(uintptr_t)t->stack, hi = lo + t->stack_size;
    return a >= lo && a < hi && hi - a >= n;
}

/* An argument value that points at a live object on this thread's guest stack: at or above the guest's
 * stack pointer less the 128-byte red zone. Memory further down is dead and may be made inaccessible
 * by the guest (a guard page at the stack's low end, as language runtimes install), so a register that
 * merely holds such an address is not read. */
enum { GUEST_RED_ZONE = 128 };
static bool on_live_guest_stack(const hao_thread *t, uint64_t a, uint64_t n)
{
    uint64_t sp = t->cpu.x[31];
    return on_guest_stack(t, a, n) && a >= (sp > GUEST_RED_ZONE ? sp - GUEST_RED_ZONE : 0);
}

/* Replace the guest function at *slot with its entry point; true if this call did it. */
static bool patch(uint64_t *slot, uint64_t guest, uint64_t entry)
{
    if (entry == guest || __atomic_load_n(slot, __ATOMIC_RELAXED) != guest) return false;
    /* constant data of a guest image (a global block, a descriptor) is read-only once the image is
     * initialized: written for this one store */
    if (hao_image_sealed_at((uint64_t)(uintptr_t)slot, 8)) {
        hao_crit_enter();
        bool ok = hao_image_sealed_cas((uint64_t)(uintptr_t)slot, guest, entry);
        hao_crit_leave();
        return ok;
    }
    return __atomic_compare_exchange_n(slot, &guest, entry, false, __ATOMIC_RELAXED, __ATOMIC_RELAXED);
}

/* (guest invoke, canonical parsed signature) -> native entry. A plain first
 * encounter must not hide a later known signature. abi.c interns by copied
 * encoding content, so descriptor/string address reuse cannot alias types.
 * Typed thunks use the same stable identity in jit.c. Lock-free map reads. */
static hao_gmap invokes = HAO_GMAP_INIT(3, 2, 8, 15);
static pthread_mutex_t invoke_lock = PTHREAD_MUTEX_INITIALIZER;

/* fork child: see the lock comment in jit.c */
void hao_blocks_fork_child(void) { invoke_lock = (pthread_mutex_t)PTHREAD_MUTEX_INITIALIZER; }

static uint64_t entry_for_invoke(uint64_t guest, const char *sig)
{
    if (!guest) return 0;
    uint64_t key[2] = {guest, (uint64_t)(uintptr_t)hao_sig_identity(sig)};
    const uint64_t *c = hao_gmap_get(&invokes, key);
    if (c) return c[2];
    uint64_t e = 0;
    bool fresh;
    hao_crit_enter();
    pthread_mutex_lock(&invoke_lock);
    uint64_t *s = hao_gmap_claim(&invokes, key, &fresh);
    if (s && !fresh) e = s[2];
    else if (s) {
        e = sig ? hao_guest_entry_for_sig(guest, sig) : hao_thunk_for(guest);
        /* thunk area full (logged there): keep the fault path, retry
         * later. Without executable memory the guest address is the
         * entry for good (its signature, if any, was noted for
         * hao_callback). */
        if (!(e == guest && hao_have_thunks())) { s[2] = e; hao_gmap_publish(&invokes, s, key); }
    }
    pthread_mutex_unlock(&invoke_lock);
    hao_crit_leave();
    if (!s) {
        /* table full: the same entry, uncached (hao_guest_entry_for_sig
         * shares signature thunks itself) */
        static int full;
        if (!__atomic_exchange_n(&full, 1, __ATOMIC_RELAXED)) {
            HAO_LOG(0, "block invoke table full: invoke entries are no longer cached\n");
        }
        e = sig ? hao_guest_entry_for_sig(guest, sig) : hao_thunk_for(guest);
    }
    return e;
}

/* Exact compiler descriptor signature, with the same guest-image bounds used
 * for preparation. No speculative native descriptor or arbitrary heap string. */
static const char *block_signature(const uint64_t *b)
{
    uint32_t flags = (uint32_t)b[1];
    uint64_t desc = b[3];
    if (!(flags & BLOCK_HAS_SIGNATURE) || (flags & BLOCK_SMALL_DESCRIPTOR) || !desc || (desc & 7) ||
        !in_guest_image(desc, 16 + ((flags & BLOCK_HAS_COPY_DISPOSE) ? 16 : 0) + 8)) return NULL;
    const uint64_t *d = (const void *)(uintptr_t)desc;
    uint64_t a = d[(flags & BLOCK_HAS_COPY_DISPOSE) ? 4 : 2];
    return a && in_guest_image(a, 1) ? (const char *)(uintptr_t)a : NULL;
}

/* b points at a readable block literal of at least 32 bytes */
static void prepare_block(uint64_t *b)
{
    uint32_t flags = (uint32_t)b[1];
    uint64_t desc = b[3];
    bool desc_ok = !(flags & BLOCK_SMALL_DESCRIPTOR) && desc && !(desc & 7) &&
                   in_guest_image(desc, 16 + ((flags & BLOCK_HAS_COPY_DISPOSE) ? 16 : 0) + ((flags & BLOCK_HAS_SIGNATURE) ? 8 : 0));
    uint64_t *d = desc_ok ? (uint64_t *)(uintptr_t)desc : NULL;

    uint64_t inv = b[2];
    uint64_t guest = hao_thunk_target(inv);   /* ordinary plain thunk only */
    if (!guest) guest = inv;
    if (hao_is_guest_callee(guest)) {
        const char *sig = block_signature(b);
        /* Keep previously plain nonvoid/unknown entries on their old path.
         * Compiler void encodings start with v; other forms remain generic. */
        if (guest == inv || (sig && sig[0] == 'v'))
            if (patch(&b[2], inv, entry_for_invoke(guest, sig))) __atomic_fetch_add(&st_invokes, 1, __ATOMIC_RELAXED);
    }
    if (d && (flags & BLOCK_HAS_COPY_DISPOSE)) {
        /* descriptors are shared, constant data in the guest image (its
         * __DATA_CONST, read-only once the image is initialized: patch
         * writes it for the one store); patching them is idempotent and
         * each helper is patched once */
        for (int k = 2; k <= 3; k++) {
            uint64_t h = d[k];
            if (!hao_is_guest_callee(h)) continue;
            if (patch(&d[k], h, hao_thunk_for(h))) __atomic_fetch_add(&st_helpers, 1, __ATOMIC_RELAXED);
        }
    }
}

static bool is_block_isa(uint64_t isa)
{
    return isa == (uint64_t)(uintptr_t)_NSConcreteStackBlock || isa == (uint64_t)(uintptr_t)_NSConcreteGlobalBlock ||
           isa == (uint64_t)(uintptr_t)_NSConcreteMallocBlock;
}

/* a __block byref on the guest stack: thunk its keep/destroy helpers */
static void prepare_byref(uint64_t *r)
{
    for (int k = 2; k <= 3; k++) {
        uint64_t h = r[k + 1];      /* keep at +24, destroy at +32 */
        if (hao_is_guest_callee(h) && patch(&r[k + 1], h, hao_thunk_for(h))) __atomic_fetch_add(&st_byref, 1, __ATOMIC_RELAXED);
    }
}

/* N words at A into W, false if any is unreadable. A fault-tolerant load
 * per word (hao_probe_read8: no system call; a fault, which only an
 * unmapped or unreadable value takes, ends in on_fault and resumes at its
 * fail label) where the thread may fault, else one mach_vm_read_overwrite.
 * Never libmalloc: malloc_zone_from_ptr asks every zone for the size of a
 * value, and the tiny allocator logs "NO ZONE for ptr" for a region base
 * (stale caller-saved registers hold them after native malloc code).
 *
 * A fault costs far more than the Mach call (a signal delivery: 18 us under
 * Rosetta against 0.8 us), and a stale value tends to come back on every
 * call (tests/bridge/perf cxxg: 17 pages, 20 M calls), so a page whose read
 * faulted is remembered (a direct-mapped table, process-wide, no lock) with
 * the address-space generation it was unreadable in: libhao_identity counts
 * every call that can map memory or make it readable (mmap, mprotect, the
 * mach_vm and vm map/allocate/remap/protect/read calls, shmat; hao_vm_gen).
 * While the generation is the same the page reads as unreadable with no
 * system call; after a change, Mach decides once (and a page that reads
 * now is forgotten). The heal (RW_EXACT) asks Mach for every remembered
 * page. */
#define UNREADABLE_SLOTS 256
#define UR_PAGE ((1ull << 36) - 1)   /* low bits: page number + 1 (pages below 2^47); high 28: generation */
static uint64_t unreadable[UNREADABLE_SLOTS];

static uint64_t *unreadable_slot(uint64_t a)
{
    return &unreadable[((a >> 12) * 0x9E3779B97F4A7C15ull) >> 56];
}

static void unreadable_note(uint64_t *s, uint64_t a, uint64_t gen)
{
    __atomic_store_n(s, ((a >> 12) + 1) | (gen << 36), __ATOMIC_RELAXED);
}

/* LOCAL: empty stretches of the address space. Swift passes two 32-bit numbers in one register, and 204 and 0 so packed look like the
 * address 0xcc00000000: another page for every number, so the table of pages never knew it, and each cost a fault, or two (the
 * short scan below did not note it). Reading and writing JSON took 10,000 faults a second, of 2 us or more each. All of them lie between the
 * program and the heap, where nothing is mapped. A stretch is kept in whole pieces of 4 GB: first | end << 15 | generation << 30 (28 bits),
 * and holds while the generation is the same, as a page does; after a change the kernel is asked again (1 us), which cannot fault. */
#define GAPS 4
static uint64_t gaps[GAPS];
static bool gap_ask(uint64_t a, uint64_t gen, uint64_t *slot)
{
    static const uint8_t wide[] = {10, 6, 3, 0};
    uint64_t h = a >> 32;
    for (unsigned k = 0; k < sizeof wide; k++) {
        uint64_t lo = h >> wide[k] << wide[k], hi = 0x7fff;
        mach_vm_address_t region = lo << 32;
        mach_vm_size_t bytes = 0;
        vm_region_basic_info_data_64_t info;
        mach_msg_type_number_t count = VM_REGION_BASIC_INFO_COUNT_64;
        mach_port_t object = MACH_PORT_NULL;
        kern_return_t kr = mach_vm_region(mach_task_self(), &region, &bytes, VM_REGION_BASIC_INFO_64, (vm_region_info_t)&info, &count, &object);
        if (object != MACH_PORT_NULL) mach_port_deallocate(mach_task_self(), object);
        if (kr == KERN_SUCCESS) hi = region < lo << 32 ? 0 : region >> 32;       /* it may begin below what was asked: then this piece is not empty */
        else if (kr != KERN_INVALID_ADDRESS) return false;
        if (hi > 0x7fff) hi = 0x7fff;
        if (hi <= h) continue;
        __atomic_store_n(slot, lo | hi << 15 | gen << 30, __ATOMIC_RELAXED);
        return true;
    }
    __atomic_store_n(slot, 0, __ATOMIC_RELAXED);
    return false;
}
/* Is nothing mapped around a? gen was read before. fresh: its read has just faulted */
static bool in_gap(uint64_t a, uint64_t gen, bool fresh)
{
    static uint32_t next;
    uint64_t h = a >> 32;
    for (unsigned k = 0; k < GAPS; k++) {
        uint64_t e = __atomic_load_n(&gaps[k], __ATOMIC_RELAXED), lo = e & 0x7fff, hi = e >> 15 & 0x7fff;
        if (h - lo < hi - lo) return e >> 30 == gen || gap_ask(a, gen, &gaps[k]);
    }
    return fresh && gap_ask(a, gen, &gaps[__atomic_fetch_add(&next, 1, __ATOMIC_RELAXED) % GAPS]);
}

static bool mach_read(uint64_t a, uint64_t *w, unsigned n)
{
    mach_vm_size_t copied = 0;
    return mach_vm_read_overwrite(mach_task_self(), a, 8 * n, (mach_vm_address_t)(uintptr_t)w, &copied) == KERN_SUCCESS &&
           copied == 8 * n;
}

/* RW_SCAN: the argument scan; RW_EXACT: a remembered page is read through Mach whatever the generation */
enum { RW_SCAN, RW_EXACT };

static bool read_words(const hao_thread *t, uint64_t a, uint64_t *w, unsigned n, int mode)
{
    if (!hao_probe_safe(t)) return mach_read(a, w, n);
    /* before any read: a mapping made after it changes the generation the page is noted with */
    const uint64_t *g = hao_vm_gen;
    uint64_t gen = g ? __atomic_load_n(g, __ATOMIC_ACQUIRE) & ((1ull << 28) - 1) : 0;
    if (mode == RW_SCAN && g && in_gap(a, gen, false)) return false;             /* LOCAL */
    for (unsigned k = 0; k < n; k++) {
        uint64_t f = a + 8 * k, *s = unreadable_slot(f), e = __atomic_load_n(s, __ATOMIC_RELAXED);
        if ((e & UR_PAGE) == (f >> 12) + 1) {
            if (mode == RW_SCAN && g && (e >> 36) == gen) return false;
            if (!mach_read(f, &w[k], 1)) { unreadable_note(s, f, gen); return false; }
            __atomic_compare_exchange_n(s, &e, 0, false, __ATOMIC_RELAXED, __ATOMIC_RELAXED);   /* readable now */
            continue;
        }
        if (!hao_probe_addr_ok(f) || ((f & 7) && !hao_probe_addr_ok(f + 7))) {
            /* Check both ends of the newly admitted unaligned word too. A
             * fault in the main-stack guard would kill the process. A word
             * in this thread's own live frames there cannot fault: most such
             * values are native callers' locals (hao_main_stack_live). */
            if (hao_main_stack_live(f, 8)) { memcpy(&w[k], (const void *)(uintptr_t)f, 8); continue; }
            if (!mach_read(f, &w[k], 1)) return false;
            continue;
        }
        if (!hao_probe_read8(f, &w[k])) { unreadable_note(s, f, gen); return false; }
    }
    return true;
}

/* Shared word scans use the same signal guards and unreadable-page cache.
 * An unaligned single word is allowed only wholly within one page. */
bool hao_read_guarded(uint64_t a, void *out, size_t n)
{
    if (!n || a < 4096 || a > UINT64_MAX - n) return false;
    const hao_thread *t = hao_current_peek();
    uint64_t a0 = a & ~7ull, nw = (a + n - a0 + 7) / 8, w[64];
    if (t && nw <= 64 && hao_probe_safe(t)) {
        if (!read_words(t, a0, w, (unsigned)nw, RW_EXACT)) return false;
        memcpy(out, (const char *)w + (a - a0), n);
        return true;
    }
    mach_vm_size_t got = 0;
    return mach_vm_read_overwrite(mach_task_self(), a, n, (mach_vm_address_t)(uintptr_t)out, &got) == KERN_SUCCESS && got == n;
}
bool hao_probe_read_words(const hao_thread *t, uint64_t a, uint64_t *w, unsigned n)
{
    bool single_page_word = n == 1 && (a & 4095) <= 4096 - 8;
    if (!a || ((a & 7) && !single_page_word) || !n || n > UINT32_MAX / 8 || a > UINT64_MAX - 8ull * n) return false;
    return read_words(t, a, w, n, RW_SCAN);
}

/* [a, a+n) lies in one writable VM region (one Mach call: only for a value
 * that already reads as a guest block or byref) */
static bool writable(uint64_t a, uint64_t n)
{
    mach_vm_address_t region = a;
    mach_vm_size_t bytes = 0;
    vm_region_basic_info_data_64_t info;
    mach_msg_type_number_t count = VM_REGION_BASIC_INFO_COUNT_64;
    mach_port_t object = MACH_PORT_NULL;
    kern_return_t kr = mach_vm_region(mach_task_self(), &region, &bytes,
        VM_REGION_BASIC_INFO_64, (vm_region_info_t)&info, &count, &object);
    if (object != MACH_PORT_NULL) mach_port_deallocate(mach_task_self(), object);
    return kr == KERN_SUCCESS && region <= a && bytes >= n && a - region <= bytes - n && (info.protection & VM_PROT_WRITE);
}

/* Swift async frames contain stack-block literals in heap storage, and
 * guest code moves block literals into the interior of allocations, where
 * malloc_size cannot validate them. A value outside the guest stack, the
 * guest images and the shared cache is read word by word (read_words):
 * only a known block ISA, guest invoke and guest descriptor opt into
 * rewriting, and its VM region must be writable. Scalars and invalid
 * pointers remain untouched. */
extern const void *_dyld_get_shared_cache_range(size_t *length);
static uint64_t block_cache_lo, block_cache_hi;
static pthread_once_t block_cache_once = PTHREAD_ONCE_INIT;
static bool block_cache_known;   /* the bounds are set: per-word checks skip pthread_once's call */
static void block_cache_bounds(void)
{
    size_t size = 0;
    block_cache_lo = (uint64_t)(uintptr_t)_dyld_get_shared_cache_range(&size);
    block_cache_hi = block_cache_lo + size;
    __atomic_store_n(&block_cache_known, true, __ATOMIC_RELEASE);
}
static inline void block_cache_init(void)
{
    if (!__atomic_load_n(&block_cache_known, __ATOMIC_ACQUIRE)) pthread_once(&block_cache_once, block_cache_bounds);
}
/* Nor the main thread's native stack window (signals.c): guest code writes its block literals on its own
 * stack (on_guest_stack, asked first) or moves them to the heap, never into a native frame, and an
 * address there can be read only through Mach (xnu takes any protection fault in it for an overflow).
 * Native code on the main thread passes pointers to its own frames constantly (Swift indirect values
 * through guest callbacks): one Mach read per such argument was most of MenuBarAgent's argument scan. */
static bool heap_candidate(uint64_t a)
{
    if (a < 0x100000000ull || a >= 0x0000800000000000ull || (a & 7)) return false;
    block_cache_init();
    return (a < block_cache_lo || a >= block_cache_hi) && !hao_in_main_stack_window(a);
}
static bool heap_guest_block(hao_thread *t, uint64_t a)
{
    if (!heap_candidate(a)) return false;
    uint64_t b[4];
    if (!read_words(t, a, b, 1, RW_SCAN) || !is_block_isa(b[0]) || !read_words(t, a + 8, b + 1, 3, RW_SCAN)) return false;
    uint64_t guest = hao_thunk_target(b[2]);
    if (!guest) guest = b[2];
    if (!hao_is_guest_callee(guest) || !in_guest_image(b[3], 16)) return false;
    if (guest != b[2]) {
        /* A healed plain block is not new work unless its authoritative void
         * descriptor resolves to a different typed entry. In particular do
         * not add a VM-region query on every ordinary nonvoid block visit. */
        const char *sig = block_signature(b);
        if (!sig || sig[0] != 'v') return false;
        uint64_t entry = entry_for_invoke(guest, sig);
        if (entry == b[2] || entry == guest) return false;
    }
    return writable(a, sizeof b);
}

/* The first word of a value that lies on the guest stack, in a guest image or (read_words checked) on
 * the heap: a guest function pointer lies in a guest image too, and its first word is code (hao/code.h) */
static uint64_t first_word(const uint64_t *b, bool stack)
{
    uint64_t w;
    memcpy(&w, stack ? (const void *)b : hao_code_view((uint64_t)(uintptr_t)b, 8), 8);
    return w;
}

/* image: a may lie in a guest image (hao_guest_range_maybe; false only when it cannot) */
static void prepare_arg_in(hao_thread *t, uint64_t a, bool image)
{
    if (!a || (a & 7)) return;
    bool stack = on_live_guest_stack(t, a, 48);
    if (!stack && !(image && in_guest_image(a, 32)) && !heap_guest_block(t, a)) return;
    uint64_t *b = (uint64_t *)(uintptr_t)a;
    if (is_block_isa(first_word(b, stack))) { prepare_block(b); return; }
    if (stack && b[0] <= 1 && b[1] == a && ((uint32_t)b[2] & BLOCK_BYREF_HAS_COPY_DISPOSE) && (uint32_t)(b[2] >> 32) >= 48)
        prepare_byref(b);
}

static void prepare_arg(hao_thread *t, uint64_t a) { prepare_arg_in(t, a, true); }

/* LOCAL ADDITION: what the scan below asks of a value first. It runs before every call into macOS, which reads up to eight registers,
 * most of them stale, and asking each question in full (two image searches, one among all functions of the image, a read with all its
 * precautions) took longer than all the rest of the call. Nearly every value is one of these and needs nothing: unaligned; in the
 * shared cache; in the main thread's native stack; on the guest's stack or the heap, with a first word that is no block's; in an image,
 * the same value as before (a class, a constant: static_plain). True: nothing to do for it. The full questions answer the rest. */
static uint64_t static_plain[1024];     /* address | generation of the image list << 48: in an image with 32 bytes after it, no function */
typedef struct { uint64_t stack_lo, stack_size, live, gen, vm; bool probe; } scan_ctx;
/* scan_pointers' bounds, each twice; known once */
static struct { __m128i sign, low, base, span, cache, cspan, ms, mspan; bool known; } scan_v;
__attribute__((noinline, cold)) static void scan_bounds(void)
{
    block_cache_init();
    uint64_t main_lo, main_size;
    hao_main_stack_window(&main_lo, &main_size);
    const uint64_t top = 1ull << 63;
    scan_v.sign = _mm_set1_epi64x(INT64_MIN);
    scan_v.low = _mm_set1_epi64x(3);
    scan_v.base = _mm_set1_epi64x(0x100000000ll);
    scan_v.span = _mm_set1_epi64x((long long)((0x800000000000ull - 0x100000000ull) ^ top));
    scan_v.cache = _mm_set1_epi64x((long long)block_cache_lo);
    scan_v.cspan = _mm_set1_epi64x((long long)((block_cache_hi - block_cache_lo) ^ top));
    scan_v.ms = _mm_set1_epi64x((long long)main_lo);
    scan_v.mspan = _mm_set1_epi64x((long long)(main_size ^ top));
    if (main_size) __atomic_store_n(&scan_v.known, true, __ATOMIC_RELEASE);       /* else asked again: not known this early */
}
static inline uint64_t *static_plain_at(uint64_t a) { return &static_plain[(a * 0x9E3779B97F4A7C15ull) >> 54]; }
static inline void scan_begin(scan_ctx *s, const hao_thread *t)
{
    if (__builtin_expect(!__atomic_load_n(&scan_v.known, __ATOMIC_ACQUIRE), 0)) scan_bounds();
    s->stack_lo = (uint64_t)(uintptr_t)t->stack;
    s->stack_size = t->stack_size;
    s->live = t->cpu.x[31] > GUEST_RED_ZONE ? t->cpu.x[31] - GUEST_RED_ZONE : 0;
    s->gen = __atomic_load_n(&hao_image_gen, __ATOMIC_ACQUIRE) << 48;
    s->probe = hao_probe_safe(t) && __atomic_load_n(&scan_v.known, __ATOMIC_RELAXED);
    const uint64_t *g = hao_vm_gen;
    s->vm = g ? __atomic_load_n(g, __ATOMIC_ACQUIRE) & ((1ull << 28) - 1) : UINT64_MAX;
}
/* for a value scan_pointers chose */
static inline bool scan_skip(const scan_ctx *s, uint64_t a)
{
    uint64_t w;
    if (a - s->stack_lo < s->stack_size) {
        if (a & 7) return true;
        if (a < s->live || s->stack_lo + s->stack_size - a < 48) return false;
        memcpy(&w, (const void *)(uintptr_t)a, 8);
        return !is_block_isa(w) && w > 1;                            /* 0 and 1: perhaps a byref */
    }
    if (hao_guest_range_maybe(a)) {
        if (__atomic_load_n(static_plain_at(a), __ATOMIC_RELAXED) != (a | s->gen)) return false;
        if (a & 7) return true;
        memcpy(&w, hao_code_view(a, 8), 8);
        return !is_block_isa(w);
    }
    if (a & 7) return true;                                          /* heap_candidate, the rest of which scan_pointers asked */
    if (!s->probe) return false;
    uint64_t e = __atomic_load_n(unreadable_slot(a), __ATOMIC_RELAXED);
    if ((e & UR_PAGE) == (a >> 12) + 1) return e >> 36 == s->vm;     /* still unreadable: read_words' answer too */
    if (s->vm != UINT64_MAX && in_gap(a, s->vm, false)) return true;
    if (hao_probe_read8(a, &w)) return !is_block_isa(w);
    if (s->vm == UINT64_MAX) return false;
    if (!in_gap(a, s->vm, true)) unreadable_note(unreadable_slot(a), a, s->vm);
    return true;                                                     /* unreadable: nobody's block. Asking in full would fault again */
}
/* Which of the eight values at v can need anything at all: bit k. The tests that look at the value alone, two values at a time:
 * unaligned, below 4 GB (no guest image, stack or heap is there: the page zero of arm64 programs), above 2^47, in the shared cache,
 * in the main thread's native stack. */
__attribute__((target("sse4.2"))) static inline unsigned scan_pointers(const uint64_t *v)
{
    const __m128i sign = scan_v.sign, low = scan_v.low, zero = _mm_setzero_si128(), base = scan_v.base, span = scan_v.span;
    const __m128i cache = scan_v.cache, cspan = scan_v.cspan, ms = scan_v.ms, mspan = scan_v.mspan;
    unsigned m = 0;
    for (int k = 0; k < 8; k += 2) {
        /* one by one: translated code has just stored them so, and a load over two stores waits for both */
        __m128i x = _mm_castpd_si128(_mm_loadh_pd(_mm_load_sd((const double *)(const void *)(v + k)), (const double *)(const void *)(v + k + 1)));
        __m128i ok = _mm_and_si128(_mm_cmpeq_epi64(_mm_and_si128(x, low), zero), _mm_cmpgt_epi64(span, _mm_xor_si128(_mm_sub_epi64(x, base), sign)));
        __m128i no = _mm_or_si128(_mm_cmpgt_epi64(cspan, _mm_xor_si128(_mm_sub_epi64(x, cache), sign)),
                                  _mm_cmpgt_epi64(mspan, _mm_xor_si128(_mm_sub_epi64(x, ms), sign)));
        m |= (unsigned)_mm_movemask_pd(_mm_castsi128_pd(_mm_andnot_si128(no, ok))) << k;
    }
    return m;
}
void hao_scan_forget(uint64_t a) { __atomic_store_n(static_plain_at(a), 0, __ATOMIC_RELAXED); }
/* a was asked in full: no function */
static inline void scan_note(const scan_ctx *s, uint64_t a)
{
    if ((a & 7) || in_guest_image(a, 32)) __atomic_store_n(static_plain_at(a), a | s->gen, __ATOMIC_RELAXED);
}

/* Stack argument slots scanned for blocks at each native call. Only the
 * blocks and byrefs they point to are prepared; the slots themselves are
 * never rewritten (a slot holding a guest function address may be a saved
 * register or a local, not an argument). */
#define STACK_ARG_SLOTS 8

/* A native function is about to receive the guest's x0-x7: give guest
 * function pointers, blocks and byrefs among them native entry points.
 * Blocks among the first stack argument slots are prepared too. mask
 * (hao/bridge.h argmask) names the slots a typed plan says may carry guest
 * code: bits 0-7 x0-x7, bits 8-15 the stack slots; HAO_BR_SCAN_ALL is the
 * untyped scan. */
void hao_thunk_native_args_mask(hao_thread *t, unsigned mask, bool swiftcc)
{
    hao_swift_objects_args(t);
    hao_cpu *c = &t->cpu;
    bool on = enabled();
    scan_ctx sc;
    scan_begin(&sc, t);
    for (unsigned m = mask & 0xffu & scan_pointers(c->x); m; m &= m - 1) {
        int k = __builtin_ctz(m);
        uint64_t a = c->x[k];
        if (scan_skip(&sc, a)) continue;
        /* most values (integers, heap and native pointers) lie in no guest image: one range search
         * answers both image lookups for them */
        bool image = hao_guest_range_maybe(a);
        if (image && hao_is_guest_function(a)) { c->x[k] = swiftcc ? hao_swift_thunk_for(a) : hao_thunk_for(a); continue; }
        if (image) scan_note(&sc, a);
        if (on) prepare_arg_in(t, a, image);
    }
    if (!on || !(mask >> 8) || !on_guest_stack(t, c->x[31], 8 * STACK_ARG_SLOTS)) return;
    const uint64_t *sp = (const uint64_t *)(uintptr_t)c->x[31];
    for (unsigned m = (mask >> 8) & 0xffu & scan_pointers(sp); m; m &= m - 1) {
        int k = __builtin_ctz(m);
        if (!(sp[k] & 7) && !scan_skip(&sc, sp[k])) prepare_arg(t, sp[k]);
    }
}

void hao_thunk_native_args(hao_thread *t) { hao_thunk_native_args_mask(t, HAO_BR_SCAN_ALL, false); }

/* A native Swift function's stack arguments: the N 8-byte guest stack words at sp + off[k] are
 * arguments (the call's layout says so), and a guest function among them gets a Swift entry, as one in
 * x0-x7 does: a Swift function value is called with an indirect result's buffer in rax. mask: bits 8-15
 * the argument slots a typed plan says may carry code (HAO_BR_SCAN_ALL: every one). */
void hao_thunk_native_stack_swift(hao_thread *t, const uint16_t *off, int n, unsigned mask)
{
    uint64_t sp = t->cpu.x[31];
    for (int k = 0; k < n; k++) {
        if (mask != HAO_BR_SCAN_ALL && (k >= 8 || !(mask >> (8 + k) & 1))) continue;
        if ((off[k] & 7) || !on_guest_stack(t, sp + off[k], 8)) continue;
        uint64_t *slot = (uint64_t *)(uintptr_t)(sp + off[k]), a = *slot;
        if (a && hao_guest_range_maybe(a) && hao_is_guest_function(a)) *slot = hao_swift_thunk_for(a);
    }
}

/* One argument of a generated thunk pair's native half (hao/bridge.h) that
 * may carry guest code: what the argument scan does for one slot. A guest
 * function with a known, non-trivial signature gets a signature thunk. */
uint64_t hao_bridge_code_arg(uint64_t a, const char *enc)
{
    hao_swift_object_prepare(a);
    if (!a) return a;
    if (hao_is_guest_function(a)) return enc && !hao_sig_simple(enc) ? hao_guest_entry_for_sig(a, enc) : hao_thunk_for(a);
    if (enabled()) prepare_arg(hao_current(), a);
    return a;
}

/* a points at a guest block literal or a __block byref prepare_arg would act on */
static bool code_object(hao_thread *t, uint64_t a)
{
    if (!a || (a & 7)) return false;
    bool stack = on_live_guest_stack(t, a, 48);
    if (!stack && !in_guest_image(a, 32) && !heap_guest_block(t, a)) return false;
    const uint64_t *b = (const uint64_t *)(uintptr_t)a;
    if (is_block_isa(first_word(b, stack))) return true;
    return stack && b[0] <= 1 && b[1] == a && ((uint32_t)b[2] & BLOCK_BYREF_HAS_COPY_DISPOSE) && (uint32_t)(b[2] >> 32) >= 48;
}

/* HAO_BRIDGE_CHECK: the slots (argmask bits) the full scan would act on --
 * a guest function, block or byref -- without changing anything. */
unsigned hao_args_code_slots(hao_thread *t)
{
    hao_cpu *c = &t->cpu;
    unsigned r = 0;
    for (int k = 0; k < 8; k++) {
        uint64_t a = c->x[k];
        if (a && (hao_is_guest_function(a) || code_object(t, a))) r |= 1u << k;
    }
    if (!on_guest_stack(t, c->x[31], 8 * STACK_ARG_SLOTS)) return r;
    const uint64_t *sp = (const uint64_t *)(uintptr_t)c->x[31];
    for (int k = 0; k < STACK_ARG_SLOTS; k++) if (code_object(t, sp[k])) r |= 1u << (8 + k);
    return r;
}

/* The NX-fault path: native code called guest function `target` with a0 in
 * rdi. Block invokes, copy/dispose helpers and byref keep/destroy helpers
 * all take their block or byref first. If a0 is one (a heap copy native
 * code made from a block hao never saw, a block inside a structure, ...)
 * whose helper is `target`, prepare it now so later calls use thunks. The
 * current call proceeds on the plain bridge as before. */
bool hao_blocks_heal(uint64_t a0, uint64_t target)
{
    if (!enabled() || !a0 || (a0 & 7)) return false;
    hao_thread *t = hao_current();
    bool stack = on_live_guest_stack(t, a0, 48), heap = false;
    uint64_t w[6];
    unsigned nw = 0;   /* words of a heap a0 known readable */
    if (!stack && !in_guest_image(a0, 32)) {
        /* a heap block or byref (read_words: not through libmalloc) */
        if (!heap_candidate(a0) || !read_words(t, a0, w, 4, RW_EXACT)) return false;
        heap = true;
        nw = 4;
        if (!is_block_isa(w[0]) && read_words(t, a0 + 32, w + 4, 2, RW_EXACT)) nw = 6;
    }
    uint64_t *b = (uint64_t *)(uintptr_t)a0;
    if (is_block_isa(heap ? b[0] : first_word(b, stack))) {
        uint32_t flags = (uint32_t)b[1];
        bool hit = b[2] == target;
        uint64_t desc = b[3];
        if (!hit && (flags & BLOCK_HAS_COPY_DISPOSE) && !(flags & BLOCK_SMALL_DESCRIPTOR) && desc && !(desc & 7) &&
            in_guest_image(desc, 32)) {
            const uint64_t *d = (const uint64_t *)(uintptr_t)desc;
            hit = d[2] == target || d[3] == target;
        }
        if (!hit || (heap && !writable(a0, 32))) return false;
        prepare_block(b);
        __atomic_fetch_add(&st_healed, 1, __ATOMIC_RELAXED);
        return true;
    }
    /* byref: {isa 0/1, forwarding (itself), flags, size, keep, destroy} */
    if ((stack || (heap && nw == 6)) && b[0] <= 1 && b[1] == a0 &&
        ((uint32_t)b[2] & BLOCK_BYREF_HAS_COPY_DISPOSE) && (uint32_t)(b[2] >> 32) >= 48 && (b[3] == target || b[4] == target) &&
        (!heap || writable(a0, 48))) {
        prepare_byref(b);
        __atomic_fetch_add(&st_healed, 1, __ATOMIC_RELAXED);
        return true;
    }
    return false;
}

/* A native method is about to receive x0-x7: blocks only. A slot holding
 * a guest function address keeps it here: only the method's encoding says
 * whether the slot is a function pointer the method will call or a value it
 * hands back (a void * context, an NSValue's pointer) that guest code
 * compares with its own address (hao_thunk_native_code_slots). */
void hao_thunk_native_blocks_in(hao_thread *t, unsigned regs)
{
    hao_swift_objects_args(t);
    if (!enabled()) return;
    scan_ctx sc;
    scan_begin(&sc, t);
    for (unsigned m = regs & 0xffu & scan_pointers(t->cpu.x); m; m &= m - 1) {
        uint64_t a = t->cpu.x[__builtin_ctz(m)];
        if ((a & 7) || scan_skip(&sc, a)) continue;
        if (hao_guest_range_maybe(a) && !hao_is_guest_function(a)) scan_note(&sc, a);
        prepare_arg(t, a);
    }
}
void hao_thunk_native_blocks(hao_thread *t) { hao_thunk_native_blocks_in(t, 0xff); }

/* A native method is about to receive the argument slots its encoding
 * types as code (hao_sig_msgsend_facts: '^?' function pointers, '@?' blocks,
 * those fields of an aggregate passed by value): a guest function there gets
 * its thunk, a block or byref in a stack slot its helpers (hao_thunk_native_blocks
 * did x0-x7). The typed stack slots are the callee's incoming arguments, so
 * they are rewritten in place. */
void hao_thunk_native_code_slots(hao_thread *t, unsigned slots)
{
    hao_cpu *c = &t->cpu;
    for (unsigned m = slots & 0xffu; m; m &= m - 1) {
        int k = __builtin_ctz(m);
        if (c->x[k] && hao_is_guest_function(c->x[k])) c->x[k] = hao_thunk_for(c->x[k]);
    }
    if (!(slots >> 8) || !on_guest_stack(t, c->x[31], 8 * STACK_ARG_SLOTS)) return;
    uint64_t *sp = (uint64_t *)(uintptr_t)c->x[31];
    bool on = enabled();
    for (unsigned m = (slots >> 8) & 0xffu; m; m &= m - 1) {
        int k = __builtin_ctz(m);
        uint64_t a = sp[k];
        if (!a) continue;
        if (hao_is_guest_function(a)) sp[k] = hao_thunk_for(a);
        else if (on) prepare_arg(t, a);
    }
}

/* Load time: every global block literal in the image's data. */
void hao_blocks_register_image(hao_image *img)
{
    if (!enabled()) return;
    uint64_t isa = (uint64_t)(uintptr_t)_NSConcreteGlobalBlock;
    for (int s = 0; s < img->nsects; s++) {
        if (strncmp(img->sects[s].seg, "__DATA", 6) && strncmp(img->sects[s].seg, "__AUTH", 6)) continue;
        uint32_t type = img->sects[s].flags & SECTION_TYPE;   /* a block literal is never zero-fill */
        if (type == S_ZEROFILL || type == S_GB_ZEROFILL || type == S_THREAD_LOCAL_ZEROFILL) continue;
        uint64_t a = (img->sects[s].addr + 7) & ~7ull, end = img->sects[s].addr + img->sects[s].size;
        for (; a + 32 <= end; a += 8) {
            uint64_t *b = (uint64_t *)(uintptr_t)a;
            if (b[0] != isa || (b[1] >> 32) || !((uint32_t)b[1] & BLOCK_IS_GLOBAL) || !hao_is_guest_callee(b[2])) continue;
            prepare_block(b);
            st_global++;
        }
    }
}

/* The native block at a, when its invoke function is inv and it carries an
 * ObjC signature: the signature (hao_bridge_kind_for_enc types the call).
 * Every read guarded (hao_read_guarded: no Mach call where the thread may
 * take a fault): a is whatever x0 held at a call of inv. */
const char *hao_native_block_sig(uint64_t a, uint64_t inv)
{
    uint64_t b[4], d[5];
    if (!a || (a & 7) || a < 0x1000 || a >= 0x0000800000000000ull || hao_image_for_addr(a)) return NULL;
    if (!hao_read_guarded(a, b, sizeof b) || !is_block_isa(b[0]) || b[2] != inv) return NULL;
    uint32_t flags = (uint32_t)b[1];
    if (!(flags & BLOCK_HAS_SIGNATURE) || (flags & BLOCK_SMALL_DESCRIPTOR) || !b[3] || (b[3] & 7)) return NULL;
    if (!hao_read_guarded(b[3], d, sizeof d)) return NULL;
    uint64_t sig = d[(flags & BLOCK_HAS_COPY_DISPOSE) ? 4 : 2];
    if (!sig) return NULL;
    /* The string up to its NUL, read in guarded pieces that never cross a page: a
     * signature may start anywhere in __cstring, so where it crosses a page (or is
     * longer than one piece) depends only on the image's layout. Up to 4096 bytes,
     * the most type_by_objc keeps (arena_str); longer is left untyped. */
    char probe[256];
    for (uint64_t at = sig, left = 4096; left;) {
        size_t n = 4096 - (size_t)(at & 4095);
        if (n > sizeof probe) n = sizeof probe;
        if (n > left) n = (size_t)left;
        if (!hao_read_guarded(at, probe, n)) return NULL;
        if (memchr(probe, 0, n)) return (const char *)(uintptr_t)sig;
        at += n;
        left -= n;
    }
    return NULL;
}

/* The signature address of the native block at a whose invoke is inv, read as the argument scan
 * reads (read_words: no Mach call for an ordinary readable address); 0 when a is no such block or it
 * has no signature. Only the words the answer needs: the per-call check of a block-typed invoke plan
 * (bridge.c hao_bridge_block_recheck) compares it with the plan's own string and checks the whole
 * block (hao_native_block_sig) when they differ. */
uint64_t hao_native_block_sigptr(const hao_thread *t, uint64_t a, uint64_t inv)
{
    uint64_t b[3], sig;
    if (a < 0x1000 || a >= 0x0000800000000000ull || (a & 7)) return 0;
    if (!read_words(t, a + 8, b, 3, RW_SCAN) || b[1] != inv) return 0;   /* flags, invoke, descriptor */
    uint32_t flags = (uint32_t)b[0];
    if (!(flags & BLOCK_HAS_SIGNATURE) || (flags & BLOCK_SMALL_DESCRIPTOR) || !b[2] || (b[2] & 7)) return 0;
    if (!read_words(t, b[2] + 8 * ((flags & BLOCK_HAS_COPY_DISPOSE) ? 4 : 2), &sig, 1, RW_SCAN)) return 0;
    return sig;
}

/* a lies in the shared cache: a string there is never freed (no lock, no Mach call) */
bool hao_native_static_addr(uint64_t a)
{
    block_cache_init();
    return a >= block_cache_lo && a < block_cache_hi;
}

/* A native block reached guest code where its type is known to be a
 * block (a '@?' argument of a signature callback or a method's block
 * result). Record its invoke function's type from the block's signature:
 * the result extended (bool/char/short), or the whole call through abi.c
 * when the signature is not register-exact (a CGRect argument, say). */
void hao_note_native_block(uint64_t a)
{
    if (!a || (a & 7) || hao_image_for_addr(a)) return;        /* guest blocks are guest code's own */
    const uint64_t *b = (const uint64_t *)(uintptr_t)a;
    if (!is_block_isa(b[0])) return;
    uint32_t flags = (uint32_t)b[1];
    uint64_t inv = b[2], desc = b[3];
    if (!(flags & BLOCK_HAS_SIGNATURE) || (flags & BLOCK_SMALL_DESCRIPTOR) || !desc || (desc & 7) || !inv) return;
    if (hao_image_for_code(inv) || hao_guest_of_entry(inv)) return;
    const hao_plan *known = hao_bridge_lookup(inv);
    if (known && known->cls != HAO_BR_UNKNOWN) return;
    const char *sig = (const char *)(uintptr_t)((const uint64_t *)(uintptr_t)desc)[(flags & BLOCK_HAS_COPY_DISPOSE) ? 4 : 2];
    char nk = hao_bridge_kind_for_enc(sig);
    if (nk) hao_bridge_note(inv, nk, nk == 'A' ? sig : NULL, HAO_BRS_BLOCKSIG);   /* a typed plan from the block's ObjC encoding */
}

void hao_blocks_stats(void)
{
    fprintf(stderr, "hao-blocks: global=%llu invoke_patches=%llu helper_patches=%llu byref_patches=%llu healed=%llu%s\n",
            (unsigned long long)st_global, (unsigned long long)st_invokes, (unsigned long long)st_helpers,
            (unsigned long long)st_byref, (unsigned long long)st_healed, enabled() ? "" : " (disabled)");
}
