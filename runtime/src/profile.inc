/* LOCAL ADDITION, measurement builds only (scripts/build-profile.sh defines HAO_PROFILE; never shipped): a sampling
 * profiler inside the process. `sample` stops a starting process for seconds, cannot name translated code and
 * depends on switches that signed apps ignore. Every millisecond each running thread is stopped for a moment and its
 * position and callers are noted; once a second the notes go to stderr, which works in a sandbox too.
 * A line is "HP pid ms thread frame ...", innermost first; scripts/profile-report.py adds them up. Frames:
 *   h<offset in libhao>   j<library>+<offset of the block>   s (the translator's stubs)   n<library>:<symbol> */
#include <mach/mach_vm.h>
#define PF_FRAMES 14
typedef struct { uint32_t ms, thread; uint64_t pc[PF_FRAMES]; } pf_sample;
enum { PF_MAX = 1 << 15 };
static pf_sample *pf_buf;
static uint32_t pf_n;

/* How often the interpreter helper ran, per kind of instruction (registers masked out): "HC pid declined kind calls example" */
static struct { uint64_t key, calls; uint32_t example; } pf_ops[4096];
static void pf_count(uint32_t insn, unsigned declined)
{
    uint64_t key = 1ull << 40 | (uint64_t)!!declined << 32 | (insn & ~0x001F03FFu);
    for (uint32_t h = (uint32_t)(key * 0x9E3779B97F4A7C15ull >> 52), k = 0; k < 64; k++, h = (h + 1) & 4095) {
        uint64_t have = __atomic_load_n(&pf_ops[h].key, __ATOMIC_RELAXED);
        if (!have && __atomic_compare_exchange_n(&pf_ops[h].key, &have, key, false, __ATOMIC_RELAXED, __ATOMIC_RELAXED)) have = key;
        if (have != key) continue;
        pf_ops[h].example = insn;
        __atomic_fetch_add(&pf_ops[h].calls, 1, __ATOMIC_RELAXED);
        return;
    }
}

/* The hottest blocks with their code, once each: "HB pid block-name guest-hex host-hex"; a leaf frame carries @offset into it. */
static struct { uint64_t code, pc; uint32_t count; bool shown; } pf_hot[16384];
static uint64_t pf_code;                        /* pf_block: where the block's code starts */

static bool pf_block(uint64_t a, uint64_t *pc)
{
    const gen_arena *ga = gen_arena_of(a);
    const rment *m = ga ? ga->map : rmap_all;
    uint32_t n = !m ? 0 : __atomic_load_n(ga ? &ga->n : &rmap_n, __ATOMIC_ACQUIRE);
    if (!ga) ahead_map_of(a, &m, &n);
    if (!n || m[0].code > a) return false;
    uint32_t lo = 0, hi = n - 1;
    while (lo < hi) { uint32_t mid = lo + (hi - lo + 1) / 2; if (m[mid].code <= a) lo = mid; else hi = mid - 1; }
    *pc = m[lo].pc & ~1ull;
    pf_code = m[lo].code;
    return a - m[lo].code < MAX_BLOCK_BYTES;
}
static uint32_t pf_ms;
static void pf_flush(uint64_t self)
{
    size_t cap = 4 << 20, n = 0;
    char *out = malloc(cap);
    uint64_t ran = 0, ran_b = 0, lines = 0, prev = 0;      /* library blocks that ran, their bytes, the 64-byte lines they touch */
    for (uint32_t k = 0; seen_on && k + 1 < rmap_n; k++) {
        uint64_t c = rmap_all[k].code, l = rmap_all[k + 1].code - c; uint8_t *s = seen + ((c - (uint64_t)(uintptr_t)cache) >> 4); bool any = false;
        for (uint64_t q = 0; q < l >> 4 && q < 24; q++) any |= s[q];
        if (!any) continue;
        ran++; ran_b += l;
        for (uint64_t q = c >> 6; q <= (c + l - 1) >> 6; q++) if (q != prev) { lines++; prev = q; }
    }
    uint64_t ahead_ran = 0;
    for (uint32_t q = 0; seen_on && q < ahead_nmaps; q++)
        for (uint32_t k = 0; k < ahead_maps[q].n; k++) {
            uint64_t c = ahead_maps[q].map[k].code; uint8_t *s = seen + ((c - (uint64_t)(uintptr_t)cache) >> 4);
            for (uint64_t i = 0; i < 24 && (k + 1 == ahead_maps[q].n || c + 16 * i < ahead_maps[q].map[k + 1].code); i++) if (s[i]) { ahead_ran++; break; }
        }
    if (out) n += (size_t)snprintf(out, 300, "HS %d %u up %llu ahead %llu ahead_ran %llu ahead_ms %llu blocks %llu generated %llu dropped %llu turns %u writes %llu links %llu lib_kb %llu gen_kb %llu ran %llu ran_kb %llu lines %llu\n", getpid(), pf_ms, (unsigned long long)(clock_gettime_nsec_np(CLOCK_UPTIME_RAW) / 1000000), st_ahead_blocks, ahead_ran, st_ahead_us / 1000, st_blocks, pf_gen_blocks, pf_dropped,
                              st_gen_turns, st_wx, st_links, (unsigned long long)(cache_ptr - cache) >> 10, (unsigned long long)(gen_arenas[gen_cur].ptr - gen_arenas[gen_cur].lo) >> 10, ran, ran_b >> 10, lines);
    extern void hao_profile_faults(void);
    hao_profile_faults();
    for (uint32_t k = 0; out && k < pf_n; k++) {
        pf_sample *s = &pf_buf[k];
        if (n + 4096 > cap) { (void)!write(2, out, n); n = 0; }
        n += (size_t)snprintf(out + n, 64, "HP %d %u %x", getpid(), s->ms, s->thread);
        for (int f = 0; f < PF_FRAMES && s->pc[f]; f++) {
            size_t from = n + 1;
            uint64_t a = s->pc[f], pc; Dl_info d;
            if (cache && a >= (uint64_t)(uintptr_t)cache && a < (uint64_t)(uintptr_t)cache_top) {
                if (!pf_block(a, &pc)) { n += (size_t)snprintf(out + n, 8, " s"); continue; }
                hao_image *im = hao_image_for_code(pc);
                const char *b = im ? strrchr(im->path, '/') : NULL;
                n += (size_t)snprintf(out + n, 200, " j%s+%llx", b ? b + 1 : "?", (unsigned long long)(pc - (im ? im->base : 0)));
                if (!f) {
                    n += (size_t)snprintf(out + n, 16, "@%x~", (unsigned)(a - pf_code));
                    for (int q = -24; q < 16; q++) n += (size_t)snprintf(out + n, 4, "%02x", ((const uint8_t *)(uintptr_t)a)[q]);
                    for (uint32_t h = (uint32_t)(pf_code * 0x9E3779B97F4A7C15ull >> 50), q = 0; q < 32; q++, h = (h + 1) & 16383) {
                        if (pf_hot[h].count && (pf_hot[h].code != pf_code || pf_hot[h].pc != pc)) continue;
                        pf_hot[h].code = pf_code; pf_hot[h].pc = pc; pf_hot[h].count++;
                        break;
                    }
                }
            } else if (dladdr((void *)(uintptr_t)a, &d) && d.dli_fname) {
                const char *b = strrchr(d.dli_fname, '/'); b = b ? b + 1 : d.dli_fname;
                if ((uint64_t)(uintptr_t)d.dli_fbase == self) n += (size_t)snprintf(out + n, 40, " h%llx", (unsigned long long)(a - self));
                else n += (size_t)snprintf(out + n, 160, " n%.40s:%.100s", b, d.dli_sname ? d.dli_sname : "?");
            } else n += (size_t)snprintf(out + n, 8, " ?");
            for (size_t q = from; q < n; q++) if (out[q] == ' ') out[q] = '_';
        }
        out[n++] = '\n';
    }
    for (int k = 0; out && k < 16384; k++) {
        if (pf_hot[k].shown || pf_hot[k].count < 40) continue;
        uint64_t pc;
        if (!pf_block(pf_hot[k].code, &pc) || pc != pf_hot[k].pc) continue;
        hao_image *im = hao_image_for_code(pc);
        const char *b = im ? strrchr(im->path, '/') : NULL;
        if (n + 8192 > cap) { (void)!write(2, out, n); n = 0; }
        n += (size_t)snprintf(out + n, 200, "HB %d %s+%llx ", getpid(), b ? b + 1 : "?", (unsigned long long)(pc - (im ? im->base : 0)));
        for (int q = 0; im && q < 40; q++) { uint32_t w; memcpy(&w, hao_code_ptr(pc + 4u * (unsigned)q), 4); n += (size_t)snprintf(out + n, 12, "%08x", w); if ((w & 0x7C000000) == 0x14000000 || (w & 0xFE000000) == 0xD6000000) break; }
        out[n++] = ' ';
        for (int q = 0; q < 1200; q++) n += (size_t)snprintf(out + n, 4, "%02x", ((const uint8_t *)(uintptr_t)pf_hot[k].code)[q]);
        out[n++] = '\n';
        pf_hot[k].shown = true;
    }
    for (int k = 0; out && k < 4096; k++) {
        if (n + 4096 > cap) { (void)!write(2, out, n); n = 0; }
        if (pf_ops[k].calls > 200) n += (size_t)snprintf(out + n, 120, "HC %d %d %08x %llu %08x\n", getpid(), (int)(pf_ops[k].key >> 32 & 1), (uint32_t)pf_ops[k].key, (unsigned long long)pf_ops[k].calls, pf_ops[k].example);
    }
    if (out && n) (void)!write(2, out, n);
    free(out);
    pf_n = 0;
}
static void *pf_main(void *unused)
{
    (void)unused;
    Dl_info me; dladdr((void *)(uintptr_t)pf_main, &me);
    pthread_set_qos_class_self_np(QOS_CLASS_USER_INTERACTIVE, 0);
    pf_buf = calloc(PF_MAX, sizeof *pf_buf);
    mach_timebase_info_data_t tb; mach_timebase_info(&tb);
    uint64_t t0 = mach_absolute_time(), last = 0;
    thread_act_array_t th = NULL; mach_msg_type_number_t nth = 0;
    mach_port_t own = pthread_mach_thread_np(pthread_self());
    static uint8_t stk[16384];
    for (unsigned tick = 0; pf_buf; tick++) {
        uint32_t ms = (uint32_t)((mach_absolute_time() - t0) * tb.numer / tb.denom / 1000000);
        if (tick % 16 == 0) {
            for (unsigned k = 0; k < nth; k++) mach_port_deallocate(mach_task_self(), th[k]);
            if (th) vm_deallocate(mach_task_self(), (vm_address_t)th, nth * sizeof *th);
            th = NULL; nth = 0;
            task_threads(mach_task_self(), &th, &nth);
        }
        for (unsigned k = 0; k < nth && pf_n < PF_MAX; k++) {
            thread_basic_info_data_t bi; mach_msg_type_number_t c = THREAD_BASIC_INFO_COUNT;
            if (th[k] == own || thread_info(th[k], THREAD_BASIC_INFO, (thread_info_t)&bi, &c) || bi.run_state != TH_STATE_RUNNING) continue;
            x86_thread_state64_t r; c = x86_THREAD_STATE64_COUNT;
            if (thread_suspend(th[k])) continue;
            mach_vm_size_t got = 0;
            bool ok = !thread_get_state(th[k], x86_THREAD_STATE64, (thread_state_t)&r, &c);
            if (ok && mach_vm_read_overwrite(mach_task_self(), r.__rsp, sizeof stk, (mach_vm_address_t)(uintptr_t)stk, &got))
                if (mach_vm_read_overwrite(mach_task_self(), r.__rsp, 4096 - (r.__rsp & 4095), (mach_vm_address_t)(uintptr_t)stk, &got)) got = 0;
            thread_resume(th[k]);
            if (!ok) continue;
            pf_sample *s = &pf_buf[pf_n++];
            memset(s, 0, sizeof *s);
            s->ms = ms; s->thread = th[k]; s->pc[0] = r.__rip;
            uint64_t fp = r.__rbp;
            for (int f = 1; f < PF_FRAMES && fp >= r.__rsp && fp + 16 <= r.__rsp + got && !(fp & 7); f++) {
                uint64_t w[2]; memcpy(w, stk + (fp - r.__rsp), 16);
                s->pc[f] = w[1];
                if (w[0] <= fp) break;
                fp = w[0];
            }
        }
        pf_ms = ms;
        if (ms - last >= 250) { pf_flush((uint64_t)(uintptr_t)me.dli_fbase); last = ms; }
        usleep(1000);
    }
    return NULL;
}
static void profile_start(void)
{
    pthread_t th;
    if (!pthread_create(&th, NULL, pf_main, NULL)) pthread_detach(th);
}

/* The instructions of v[0..n) that have no fast form, each once: out[k] = {instruction, how often, how often inside a loop (from the
 * target of a conditional branch back to the branch, at most 200 instructions)}; how many there are. Each is translated alone, measuring
 * only. scripts/coverage.py asks this about all code of a program. */
__attribute__((visibility("default"))) uint32_t hao_profile_cover(const uint32_t *v, uint32_t n, uint32_t (*out)[3], uint32_t cap)
{
    static uint8_t at[64];
    static hao_image im;                                   /* of an ordinary library: the ways of blocks made while running */
    im.base = 0x100000000ull;
    enum { SLOTS = 1 << 24 };
    struct { uint32_t i, k; } *known = calloc(SLOTS, sizeof *known);      /* k: 1 fast, else 2 + place in out */
    int8_t *deep = calloc(n + 1u, 1);
    uint32_t m = 0;
    jit_cpu = hao_cpu_features() & HAO_CPU_JIT;
    for (uint32_t k = 0; k < n; k++) {
        if ((v[k] & 0xFF000010) != 0x54000000 && (v[k] & 0x7E000000) != 0x34000000) continue;
        int64_t to = (int64_t)k + sext(BITS(v[k], 23, 5), 19);
        if (to >= 0 && to < k && k - to < 200) for (int64_t q = to; q < k; q++) deep[q] = 1;
    }
    for (uint32_t k = 0; known && deep && k < n; k++) {
        uint32_t h = (v[k] * 0x9E3779B1u) >> 8;
        while (known[h].k && known[h].i != v[k]) h = (h + 1) & (SLOTS - 1);
        if (!known[h].k) {
            uint32_t insns[2] = {v[k], 0xD65F03C0};
            tctx t;
            memset(&t, 0, TCTX_CLEAR);
            t.dry = true; t.warm = true; t.cpu = jit_cpu; t.im = &im; t.base = im.base; t.base_slot = at;
            xb_init_count(&t.b, at, MAX_BLOCK_BYTES);
            unsigned before = pf_left;
            emit_block(&t, 0x100004000ull, insns, 2);
            known[h].i = v[k]; known[h].k = 1;
            if (pf_left != before && m < cap) { out[m][0] = v[k]; out[m][1] = out[m][2] = 0; known[h].k = 2 + m++; }
        }
        if (known[h].k > 1) { out[known[h].k - 2][1]++; out[known[h].k - 2][2] += (uint32_t)deep[k]; }
    }
    free(known); free(deep);
    return m;
}

/* Are all blocks of n instructions at v translatable? Straight runs as a block has them are measured, not run; those the encoder
 * rejects are counted and the first written to out: index, length. *total: how many were tried. */
uint32_t hao_profile_try(const uint32_t *v, uint32_t n, uint32_t (*out)[2], uint32_t cap, uint32_t *total)
{
    static uint8_t at[64];
    static hao_image im;
    im.base = 0x100000000ull;
    jit_cpu = hao_cpu_features() & HAO_CPU_JIT;
    uint32_t m = 0;
    *total = 0;
    for (uint32_t k = 0; k < n;) {
        uint32_t len = 0;
        while (len < 48 && k + len < n) {
            uint32_t i = v[k + len++];
            if ((i & 0x7C000000) == 0x14000000 || (i & 0xFE000000) == 0xD6000000 || (i & 0xFF000010) == 0x54000000 ||
                (i & 0x7C000000) == 0x34000000 || (i & 0xFF000000) == 0xD4000000) break;
        }
        tctx t;
        memset(&t, 0, TCTX_CLEAR);
        t.dry = true; t.warm = true; t.cpu = jit_cpu; t.im = &im; t.base = im.base; t.base_slot = at;
        xb_init_count(&t.b, at, 1 << 20);
        emit_block(&t, 0x100004000ull, v + k, (int)len);
        ++*total;
        if (t.b.bad || t.b.overflow) { if (m < cap) { out[m][0] = k; out[m][1] = len; } m++; }
        k += len;
    }
    return m;
}
