/*
 * LOCAL ADDITION: translations made ahead, on spare processors, while an image is still being bound (included by jit.c).
 *
 * An app that is one large library starts many processes, a browser one for each page, and every one translated the same tens of
 * thousands of blocks again, one after another, on the thread the user waits for. Nothing translated is kept: what may run is
 * decided by the signature of the file, checked in each process, and a stored translation would be outside it. What is kept is
 * only where in the image the blocks begin that such a process asked for, a list of offsets. When the image is mapped and its
 * signature checked, up to four threads translate the listed blocks from the image's own bytes; its thread meanwhile binds the
 * imports. A list that is wrong, old or tampered with can only make blocks nobody needs.
 *
 * Which blocks are worth it: each has a score of 0 to 3. A few processes, the first ones of a kind and then one in eight, mark
 * the blocks that ran (seen_on: a store at each block's start). One that ran goes up by 2, one that did not goes down by 1 and below 0 out
 * of the list. Blocks with a score of 2 and 3 are made first, then those with 1; one with 0 waits for another process to ask for it.
 *
 * The list: ~/Library/Application Support/Intel-Hao-Xcode27/ahead/<hash>, one per program and kind of process (its --type
 * argument). It is opened before the program's first instruction, since a helper may enter a sandbox later, and held as a file
 * port, so that no descriptor appears which the program did not open.
 *
 * Writing: each thread fills pieces of the code cache through write mappings of its own. They are closed before any block in them
 * is entered in the translation table, as in translate(). All are written first, then branches between them are set, since the
 * address of each is known by then. No thread waits for another one's new mapping (ahead_chunk_new): fork waits for all to be closed.
 */
#include <sys/fileport.h>
#include <sys/file.h>

#define AHEAD_MAGIC 0x3244414548414f48ull          /* "HOAHEAD2" */
#define AHEAD_IMAGES 32                             /* in a list */
#define AHEAD_MAX 500000u                           /* blocks of an image in a list */
#define AHEAD_MIN 200u                              /* fewer are not worth it */
#define AHEAD_THREADS 4
#define AHEAD_PROGRAM (8 << 20)                     /* a program without an app: this large at least */
#define AHEAD_CHUNK (4u << 20)                      /* at most, half a WX_SLOT */
#define AHEAD_CHUNKS 18                             /* write mappings at a time, of WX_SLOTS */
#define AHEAD_STEP 128u
#define AHEAD_LINKS (1u << 20)                      /* per thread; the memory is taken as it is used */

typedef struct { uint64_t magic, sum, words, looks; } ahead_head;   /* looks: processes that marked; then `words` 32-bit words: per image uuid[4], count, offsets | score */
typedef struct { uint8_t *code; uint32_t entry, body; } ahead_made;
typedef struct { uint8_t *site; uint64_t target; } ahead_link;
typedef struct { uint8_t *lo, *hi, *ptr, *w; hao_wx_win win; rment *map; uint32_t n, link, nlink; int thread; } ahead_chunk;
typedef struct ahead_job {
    struct ahead_job *then;                         /* the next ones, for the same threads */
    hao_image *im;
    uint32_t *off;                            /* sorted */
    uint32_t n, next, nchunk;
    int threads, writing, linking, stop, done;
    uint32_t size;                                  /* of a chunk */
    ahead_made *made;
    ahead_link *links[AHEAD_THREADS];
    uint32_t nlinks[AHEAD_THREADS];
    ahead_chunk chunk[AHEAD_CHUNKS];
} ahead_job;

/* address maps of the finished chunks, as rmap: for hao_jit_locate */
#define AHEAD_MAPS 512
static struct { uint64_t lo, hi; const rment *map; uint32_t n; } ahead_maps[AHEAD_MAPS];
static uint32_t ahead_nmaps;
static void ahead_map_of(uint64_t a, const rment **map, uint32_t *n)
{
    for (uint32_t k = __atomic_load_n(&ahead_nmaps, __ATOMIC_ACQUIRE); k-- > 0;)
        if (a - ahead_maps[k].lo < ahead_maps[k].hi - ahead_maps[k].lo) { *map = ahead_maps[k].map; *n = ahead_maps[k].n; return; }
}
static fileport_t ahead_port;                       /* the list's file */
static const uint32_t *ahead_list;                  /* read at the start; never freed */
static uint64_t ahead_words;
static ahead_job *ahead_now[8];                     /* running */
static pthread_mutex_t ahead_lock = PTHREAD_MUTEX_INITIALIZER;      /* ahead_now, starting threads; a leaf lock */
static bool ahead_recording;
static uint64_t ahead_looks;
static uint64_t st_ahead_blocks, st_ahead_us;

static uint64_t ahead_us(void) { return clock_gettime_nsec_np(CLOCK_UPTIME_RAW) / 1000; }
static void *ahead_mem(size_t n)
{
    void *m = mmap(NULL, n, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANON, -1, 0);
    return m == MAP_FAILED ? NULL : m;
}
static uint64_t ahead_sum(const uint32_t *w, uint64_t n)
{
    uint64_t h = 0x9E3779B97F4A7C15ull ^ n;
    for (uint64_t k = 0; k < n; k++) h = (h ^ w[k]) * 0x100000001B3ull;
    return h;
}
/* the block of offset off among n sorted ones, or -1 */
static int64_t ahead_find(const uint32_t *o, uint32_t n, uint64_t off)
{
    uint32_t lo = 0, hi = n;
    while (lo < hi) {
        uint32_t mid = lo + (hi - lo) / 2;
        if (o[mid] < off) lo = mid + 1; else hi = mid;
    }
    return lo < n && o[lo] == off ? (int64_t)lo : -1;
}
static const uint32_t *ahead_image_list(const uint32_t *w, uint64_t words, const uint8_t *uuid, uint32_t *n)
{
    for (uint64_t at = 0; at + 5 <= words;) {
        if (w[at + 4] > words - at - 5) break;
        if (!memcmp(&w[at], uuid, 16)) { *n = w[at + 4]; return &w[at + 5]; }
        at += 5 + (uint64_t)w[at + 4];
    }
    return NULL;
}

/* the list in fd, in memory of its own, or NULL */
static uint32_t *ahead_read(int fd, uint64_t *words, uint64_t *looks)
{
    struct stat st;
    ahead_head h;
    *words = *looks = 0;
    if (fstat(fd, &st) || !S_ISREG(st.st_mode) || st.st_uid != geteuid() || (st.st_mode & (S_IWGRP | S_IWOTH)) ||
        pread(fd, &h, sizeof h, 0) != sizeof h || h.magic != AHEAD_MAGIC || !h.words || h.words > AHEAD_IMAGES * (AHEAD_MAX + 5ull)) return NULL;
    uint32_t *w = ahead_mem(h.words * 4);
    if (!w) return NULL;
    if (pread(fd, w, h.words * 4, sizeof h) != (ssize_t)(h.words * 4) || ahead_sum(w, h.words) != h.sum) { munmap(w, h.words * 4); return NULL; }
    *words = h.words;
    *looks = h.looks;
    return w;
}

static void ahead_image(hao_image *im);
static void ahead_release(hao_image *im);
/* Before the program runs (main.c): its list. path: its own file */
void hao_ahead_open(const char *path, int argc, char **argv)
{
    const char *home = getenv("HOME");
    char p[PATH_MAX];
    if (hao_opt.no_ahead || hao_opt.interp || issetugid() || !home || home[0] != '/') return;
    uint64_t h = 0xcbf29ce484222325ull;
    for (const char *c = path; *c; c++) h = (h ^ (uint8_t)*c) * 0x100000001B3ull;
    for (int k = 1; k < argc; k++) {
        if (strncmp(argv[k], "--type=", 7) && strncmp(argv[k], "--utility-sub-type=", 19)) continue;
        for (const char *c = argv[k]; *c; c++) h = (h ^ (uint8_t)*c) * 0x100000001B3ull;
    }
    const char *dir = hao_env_tier() == HAO_ENV_OPEN ? getenv("HAO_AHEAD") : NULL;      /* tests */
    int n = dir ? snprintf(p, sizeof p, "%s", dir) : snprintf(p, sizeof p, "%s/Library/Application Support/Intel-Hao-Xcode27/ahead", home);
    if (n < 0 || n + 20 > (int)sizeof p) return;
    int fd = -1;
    /* The file must be there before the program enters a sandbox. A small tool will never have a list: only an app's program (its
     * code is in a library not loaded yet) or a large one gets one */
    struct stat own;
    const bool make = dir || strstr(path, ".app/Contents/") || (!stat(path, &own) && own.st_size > AHEAD_PROGRAM);
    for (int k = 0; k < 2 && fd < 0; k++) {
        if (k && (!make || mkdir(p, 0700))) return;             /* only below the runtime's own folder */
        snprintf(p + n, sizeof p - (size_t)n, "/%016llx", (unsigned long long)h);
        fd = open(p, O_RDWR | (make ? O_CREAT : 0) | O_NOFOLLOW | O_NONBLOCK | O_CLOEXEC, 0600);
        p[n] = 0;
        if (fd < 0 && errno != ENOENT) return;
    }
    if (fd < 0) return;
    ahead_list = ahead_read(fd, &ahead_words, &ahead_looks);
    seen_on |= ahead_looks < 6 || !((mach_absolute_time() * 0x9E3779B97F4A7C15ull) >> 61);
    if (fileport_makeport(fd, &ahead_port)) ahead_port = FILEPORT_NULL;
    close(fd);
    if (ahead_port == FILEPORT_NULL) return;
    hao_ahead_start = ahead_image;
    hao_ahead_stop = ahead_release;
}

/* Another piece of the code cache for a thread, or false: no more room, or a fork is waiting */
static bool ahead_chunk_new(ahead_job *j, int thread, int *at)
{
    if (__atomic_load_n(&j->stop, __ATOMIC_RELAXED)) return false;
    uint32_t k = __atomic_fetch_add(&j->nchunk, 1, __ATOMIC_ACQ_REL);
    if (k >= AHEAD_CHUNKS) { __atomic_store_n(&j->stop, 1, __ATOMIC_RELAXED); return false; }
    ahead_chunk *c = &j->chunk[k];
    c->map = ahead_mem(j->size / 16 * sizeof(rment));
    hao_crit_enter();
    pthread_mutex_lock(&jit_lock);
    uint8_t *p = c->map ? cache_alloc(j->size) : NULL;
    pthread_mutex_unlock(&jit_lock);
    if (p) c->w = wx_begin(p, j->size, &c->win, false);
    hao_crit_leave();
    if (!p || !c->w) { __atomic_store_n(&j->stop, 1, __ATOMIC_RELAXED); return false; }
    c->lo = c->ptr = p;
    c->hi = p + j->size;
    c->link = j->nlinks[thread];
    c->thread = thread;
    *at = (int)k;
    return true;
}
static void ahead_write(ahead_job *j, int thread)
{
    hao_image *im = j->im;
    struct aot_link links[BURST_LINKS];
    int at = -1;
    if (!ahead_chunk_new(j, thread, &at)) return;
    ahead_chunk *c = &j->chunk[at];
    while (!__atomic_load_n(&j->stop, __ATOMIC_RELAXED)) {
        uint32_t k = __atomic_fetch_add(&j->next, AHEAD_STEP, __ATOMIC_RELAXED), end = k + AHEAD_STEP;
        if (k >= j->n) return;
        for (; k < end && k < j->n; k++) {
            uint64_t pc = im->base + j->off[k];
            burst_blk b;
            size_t len = 0;
            int nl = 0, nn = 0, r = 1;
            if (!im_has_code(im, pc) || hao_is_trap(pc) || j->nlinks[thread] + BURST_LINKS > AHEAD_LINKS) continue;
            for (int turn = 0; turn < 2; turn++) {
                size_t left = (size_t)(c->hi - c->ptr);
                if (left > 1024 && (r = burst_emit(pc, im, c->w + (c->ptr - c->lo), c->w + ((uint8_t *)im->jit_slot - c->lo),
                                                   left < MAX_BLOCK_BYTES ? left : MAX_BLOCK_BYTES, links, &nl, &len, (intptr_t)c->lo - (intptr_t)c->w,
                                                   &b, NULL, &nn)) != 1) break;
                if (left >= MAX_BLOCK_BYTES) break;
                if (turn || !ahead_chunk_new(j, thread, &at)) return;
                c = &j->chunk[at];
            }
            if (r) continue;                                         /* it stays for the ordinary way */
            c->map[c->n++] = (rment){(uint64_t)(uintptr_t)c->ptr, pc | !b.warm};
            for (int l = 0; l < nl; l++) j->links[thread][j->nlinks[thread]++] = (ahead_link){c->ptr + links[l].site, links[l].target};
            c->nlink = j->nlinks[thread] - c->link;
            j->made[k] = (ahead_made){c->ptr, b.entry, b.body};
            c->ptr += (len + 15) & ~(size_t)15;
        }
    }
}
/* the branches of a thread's chunks to code that is there, then their write mappings go */
static void ahead_connect(ahead_job *j, int thread)
{
    hao_image *im = j->im;
    uint32_t chunks = __atomic_load_n(&j->nchunk, __ATOMIC_ACQUIRE);
    uint64_t set = 0;
    for (uint32_t k = 0; k < chunks && k < AHEAD_CHUNKS; k++) {
        ahead_chunk *c = &j->chunk[k];
        if (!c->w || c->thread != thread) continue;
        for (uint32_t l = c->link; l < c->link + c->nlink && !hao_opt.no_chain; l++) {
            uintptr_t site = (uintptr_t)j->links[thread][l].site & ~(uintptr_t)1;
            bool ordinary = (uintptr_t)j->links[thread][l].site & 1;
            uint64_t target = j->links[thread][l].target;
            int64_t to = target - im->base <= UINT32_MAX ? ahead_find(j->off, j->n, target - im->base) : -1;
            uint8_t *next = NULL;
            if (to >= 0 && j->made[to].code) next = j->made[to].code + (ordinary ? j->made[to].entry : j->made[to].body);
            else if ((next = lookup(target)) && !ordinary && im_has_code(im, target)) next = image_warm(target, next);
            if (!next || (site & 3) || hao_is_trap(target) || next < cache || next >= cache_end) continue;
            int32_t rel = (int32_t)((intptr_t)next - (intptr_t)(site + 4));
            memcpy(c->w + (site - (uintptr_t)c->lo), &rel, 4);
            set++;
        }
        hao_crit_enter();
        hao_wx_end(&c->win, (size_t)(c->ptr - c->lo));
        hao_crit_leave();
    }
    __atomic_fetch_add(&st_links, set, __ATOMIC_RELAXED);
}
static void ahead_publish(ahead_job *j)
{
    uint32_t chunks = j->nchunk < AHEAD_CHUNKS ? j->nchunk : AHEAD_CHUNKS, made = 0;
    hao_crit_enter();
    pthread_mutex_lock(&jit_lock);
    for (uint32_t k = 0; k < chunks && ahead_nmaps < AHEAD_MAPS; k++) {
        ahead_chunk *c = &j->chunk[k];
        if (!c->n) continue;
        ahead_maps[ahead_nmaps].lo = (uint64_t)(uintptr_t)c->lo;
        ahead_maps[ahead_nmaps].hi = (uint64_t)(uintptr_t)c->ptr;
        ahead_maps[ahead_nmaps].map = c->map;
        ahead_maps[ahead_nmaps].n = c->n;
        __atomic_store_n(&ahead_nmaps, ahead_nmaps + 1, __ATOMIC_RELEASE);
        st_bytes += (uint64_t)(c->ptr - c->lo);
    }
    (void)table_room(j->n);
    pthread_mutex_unlock(&jit_lock);
    hao_crit_leave();
    for (uint32_t k = 0; k < j->n;) {               /* in pieces: other threads want the lock */
        hao_crit_enter();
        pthread_mutex_lock(&jit_lock);
        for (uint32_t end = k + 1024; k < end && k < j->n; k++) {
            uint64_t pc = j->im->base + j->off[k];
            if (!j->made[k].code || lookup(pc) || table_used >= TABLE_MAX) continue;
            if (insert(pc, j->made[k].code + j->made[k].entry)) made++;
        }
        pthread_mutex_unlock(&jit_lock);
        hao_crit_leave();
    }
    __atomic_fetch_add(&j->im->jit_blocks, made, __ATOMIC_RELAXED);
    __atomic_fetch_add(&st_ahead_blocks, made, __ATOMIC_RELAXED);
}
static bool ahead_go(ahead_job *j);
static void *ahead_thread(void *arg)
{
    ahead_job *j = arg;
    uint64_t from = ahead_us();
    int me = __atomic_fetch_add(&j->threads, 1, __ATOMIC_ACQ_REL);
    pthread_setname_np("hao: ahead");
    ahead_write(j, me);
    __atomic_sub_fetch(&j->writing, 1, __ATOMIC_ACQ_REL);
    while (__atomic_load_n(&j->writing, __ATOMIC_ACQUIRE) > 0) usleep(50);
    ahead_connect(j, me);
    if (__atomic_sub_fetch(&j->linking, 1, __ATOMIC_ACQ_REL)) return NULL;
    ahead_publish(j);                               /* the last one */
    for (int k = 0; k < AHEAD_THREADS; k++) if (j->links[k]) munmap(j->links[k], AHEAD_LINKS * sizeof(ahead_link));
    munmap(j->made, j->n * sizeof *j->made);
    st_ahead_us += ahead_us() - from;
    pthread_mutex_lock(&ahead_lock);
    for (unsigned k = 0; k < sizeof ahead_now / sizeof *ahead_now; k++) if (ahead_now[k] == j) __atomic_store_n(&ahead_now[k], NULL, __ATOMIC_RELEASE);
    pthread_mutex_unlock(&ahead_lock);
    munmap(j->off, j->n * sizeof *j->off);
    ahead_job *then = __atomic_load_n(&j->im->released, __ATOMIC_ACQUIRE) ? NULL : j->then;
    hao_image *im = j->im;
    __atomic_store_n(&j->done, 1, __ATOMIC_RELEASE);                 /* the job stays: somebody may wait on it */
    if (!then || !ahead_go(then)) __atomic_store_n(&im->ahead_busy, false, __ATOMIC_RELEASE);
    return NULL;
}

/* pc is being made ahead: until it is there. No lock held. (A job's memory for its offsets goes when all are published; one byte
 * read after that would fault, so the job is asked under the lock.) */
static void ahead_wait(uint64_t pc)
{
    for (unsigned k = 0; k < sizeof ahead_now / sizeof *ahead_now; k++) {
        hao_crit_enter();
        pthread_mutex_lock(&ahead_lock);
        ahead_job *j = ahead_now[k];
        if (j && (pc - j->im->base > UINT32_MAX || ahead_find(j->off, j->n, pc - j->im->base) < 0)) j = NULL;
        pthread_mutex_unlock(&ahead_lock);
        hao_crit_leave();
        if (!j) continue;
        for (int t = 0; t < 10000 && !__atomic_load_n(&j->done, __ATOMIC_ACQUIRE) && !lookup(pc); t++) usleep(50);
    }
}
static inline void ahead_wait_for(uint64_t pc)
{
    bool any = false;
    for (unsigned k = 0; k < sizeof ahead_now / sizeof *ahead_now; k++) any |= __atomic_load_n(&ahead_now[k], __ATOMIC_RELAXED) != NULL;
    if (__builtin_expect(any, 0)) ahead_wait(pc);
}
/* the image goes away (its load failed, or it is unloaded) */
static void ahead_release(hao_image *im)
{
    for (unsigned k = 0; k < sizeof ahead_now / sizeof *ahead_now; k++) {
        ahead_job *j = __atomic_load_n(&ahead_now[k], __ATOMIC_ACQUIRE);
        if (!j || j->im != im) continue;
        __atomic_store_n(&j->stop, 1, __ATOMIC_RELAXED);
    }
    while (__atomic_load_n(&im->ahead_busy, __ATOMIC_ACQUIRE)) usleep(100);
}
static void ahead_fork_child(void)
{
    ahead_lock = (pthread_mutex_t)PTHREAD_MUTEX_INITIALIZER;
    memset(ahead_now, 0, sizeof ahead_now);         /* their threads were not copied */
    ahead_port = FILEPORT_NULL;
    ahead_list = NULL;
    hao_ahead_start = hao_ahead_stop = NULL;
}

static int ahead_cmp(const void *a, const void *b) { uint32_t x = *(const uint32_t *)a, y = *(const uint32_t *)b; return x < y ? -1 : x > y; }
typedef struct { hao_image *im; uint32_t *off, n, cap; } ahead_what;
static ahead_what ahead_ran[AHEAD_IMAGES];       /* what ran in this process at the last look; the recorder's */
static uint32_t ahead_nran;
/* the library blocks of map that ran, added to ran[] (offsets, unsorted) */
static bool ahead_look(const rment *map, uint32_t n, ahead_what *ran, uint32_t *nran)
{
    hao_image *last = NULL;
    uint32_t i = 0;
    for (uint32_t k = 0; k < n; k++) {
        if (!seen[(map[k].code - (uint64_t)(uintptr_t)cache) >> 4]) continue;
        uint64_t pc = map[k].pc & ~1ull;
        if (!last || !im_has_code(last, pc)) {
            last = hao_image_for_code_peek(pc);
            if (last && (last->generated || !last->has_uuid || last->aot)) last = NULL;
            for (i = 0; last && i < *nran && ran[i].im != last; i++) { }
            if (last && i == *nran) { if (i == AHEAD_IMAGES) last = NULL; else ran[(*nran)++].im = last; }
        }
        if (!last || pc - last->base > UINT32_MAX) continue;
        if (ran[i].n == ran[i].cap) {
            uint32_t cap = ran[i].cap ? ran[i].cap * 2 : 4096, *m = ahead_mem(cap * 4ull);
            if (!m) return false;
            if (ran[i].cap) { memcpy(m, ran[i].off, ran[i].n * 4ull); munmap(ran[i].off, ran[i].cap * 4ull); }
            ran[i].off = m;
            ran[i].cap = cap;
        }
        ran[i].off[ran[i].n++] = (uint32_t)(pc - last->base);
    }
    return true;
}
/* Brings what ran here into the list. down: also count what did not. False: another process has the file */
static bool ahead_save(bool first, bool down)
{
    ahead_what ran[AHEAD_IMAGES] = {{0}};
    uint32_t nran = 0, changed = 0;
    uint64_t oldw = 0, words = 0, cap = AHEAD_IMAGES * 5ull, looks = 0;
    uint32_t *old = NULL, *out = NULL;
    int fd = fileport_makefd(ahead_port);
    if (fd < 0) return true;
    fcntl(fd, F_SETFD, FD_CLOEXEC);
    if (flock(fd, LOCK_EX | LOCK_NB)) { close(fd); return false; }
    bool ok = ahead_look(rmap_all, rmap_all ? __atomic_load_n(&rmap_n, __ATOMIC_ACQUIRE) : 0, ran, &nran);
    for (uint32_t k = 0, n = __atomic_load_n(&ahead_nmaps, __ATOMIC_ACQUIRE); ok && k < n; k++) ok = ahead_look(ahead_maps[k].map, ahead_maps[k].n, ran, &nran);
    old = ahead_read(fd, &oldw, &looks);
    for (uint32_t i = 0; i < nran; i++) cap += ran[i].n;
    cap += oldw;
    if (!ok || !(out = ahead_mem(cap * 4))) goto out;
    for (uint32_t i = 0; i < nran; i++) {
        uint32_t m = ran[i].n, no = 0, nb = 0, a = 0, b = 0, g = 0, c = 0, use = 0;
        qsort(ran[i].off, m, 4, ahead_cmp);
        const uint32_t *o = old ? ahead_image_list(old, oldw, ran[i].im->uuid, &no) : NULL, *before = NULL;
        for (uint32_t k = 0; k < ahead_nran; k++) if (ahead_ran[k].im == ran[i].im) { before = ahead_ran[k].off; nb = ahead_ran[k].n; }
        if (m + no < AHEAD_MIN) continue;
        for (uint32_t k = 0; k < no; k++) use += (o[k] & 3) != 0;
        const bool less = down && m > use / 2;          /* a process that idles says little about what one at work needs */
        uint32_t *at = &out[words];
        while (a < m || b < no) {
            bool here = b >= no || (a < m && ran[i].off[a] <= (o[b] & ~3u)), there = b < no && (!here || (o[b] & ~3u) == ran[i].off[a]);
            uint32_t v = here ? ran[i].off[a] : o[b] & ~3u;
            int score = there ? (int)(o[b] & 3) : -1, was = score;
            if (here) {
                while (g < nb && before[g] < v) g++;
                if (g < nb && before[g] == v) score = score < 0 ? 1 : score;       /* it counted already */
                else score = score < 0 ? 1 : score > 1 ? 3 : score + 2;
            } else if (less) score--;
            a += here;
            b += there;
            while (here && a < m && ran[i].off[a] == v) a++;                       /* made twice */
            changed += score != was;
            if (score >= 0 && c < AHEAD_MAX) at[5 + c++] = v | (uint32_t)score;
        }
        memcpy(at, ran[i].im->uuid, 16);
        at[4] = c;
        words += 5 + (uint64_t)c;
    }
    if (words && changed >= AHEAD_MIN && changed >= oldw / 128) {
        /* images the list knows and this process has not used (yet): they stay as they are, up to a limit */
        for (uint64_t k = 0; old && k + 5 <= oldw && old[k + 4] <= oldw - k - 5; k += 5 + (uint64_t)old[k + 4]) {
            bool known = false;
            uint32_t images = 0;
            for (uint64_t q = 0; q < words; q += 5 + (uint64_t)out[q + 4], images++) known |= !memcmp(&out[q], &old[k], 16);
            if (known || images >= 8 || words + 5 + old[k + 4] > cap) continue;
            memcpy(&out[words], &old[k], (5 + (size_t)old[k + 4]) * 4);
            words += 5 + (uint64_t)old[k + 4];
        }
        ahead_head h = {AHEAD_MAGIC, ahead_sum(out, words), words, looks + first}, none = {0};     /* none: a reader meanwhile finds no list, or one with another sum */
        if (pwrite(fd, &none, sizeof none, 0) == sizeof none && pwrite(fd, out, words * 4, sizeof h) == (ssize_t)(words * 4) &&
            ftruncate(fd, (off_t)(sizeof h + words * 4)) == 0) (void)!pwrite(fd, &h, sizeof h, 0);
    }
    for (uint32_t k = 0; k < ahead_nran; k++) if (ahead_ran[k].cap) munmap(ahead_ran[k].off, ahead_ran[k].cap * 4ull);
    memcpy(ahead_ran, ran, sizeof ran);
    ahead_nran = nran;
    nran = 0;
out:
#ifdef HAO_PROFILE
    dprintf(2, "HA %d looks %llu images %u old %llu words %llu changed %u down %d\n", getpid(), (unsigned long long)looks, ahead_nran, (unsigned long long)oldw, (unsigned long long)words, changed, down);
#endif
    for (uint32_t k = 0; k < nran; k++) if (ran[k].cap) munmap(ran[k].off, ran[k].cap * 4ull);
    if (old) munmap(old, oldw * 4);
    if (out) munmap(out, cap * 4);
    flock(fd, LOCK_UN);                             /* it belongs to the open file, which the port keeps */
    close(fd);
    return true;
}
/* a process that marks what ran looks 3 s after the start and then ever more rarely, for what was used later */
static void *ahead_recorder(void *arg)
{
    (void)arg;
    pthread_setname_np("hao: ahead list");
    pthread_set_qos_class_self_np(QOS_CLASS_UTILITY, 0);
    bool down = false;
    for (unsigned s = 3, wait = 3; s < 5000 && ahead_port != FILEPORT_NULL; s += wait) {
        sleep(wait);
        for (int k = 0; k < 40 && !ahead_save(s == 3, s >= 12 && !down); k++) usleep(50000);
        down = s >= 12;                             /* once: what did not run till now */
        wait = s;
    }
    return NULL;
}

static ahead_job *ahead_new(hao_image *im, const uint32_t *list, uint32_t n, uint32_t lo, uint32_t hi, int more)
{
    uint32_t m = 0;
    for (uint32_t k = 0; k < n; k++) m += (list[k] & 3) >= lo && (list[k] & 3) <= hi;
    if (m < AHEAD_MIN) return NULL;
    ahead_job *j = ahead_mem(sizeof *j);
    if (!j) return NULL;
    j->im = im;
    j->n = m;
    j->writing = j->linking = more;
    uint64_t size = (uint64_t)m * 160 / (unsigned)more;                      /* about 130 bytes a block */
    j->size = size > AHEAD_CHUNK ? AHEAD_CHUNK : size < 1u << 19 ? 1u << 19 : ((uint32_t)size + 0xffff) & ~0xffffu;
    bool ok = (j->made = ahead_mem(m * sizeof *j->made)) != NULL && (j->off = ahead_mem(m * sizeof *j->off)) != NULL;
    for (int k = 0; k < more; k++) ok = ok && (j->links[k] = ahead_mem(AHEAD_LINKS * sizeof(ahead_link))) != NULL;
    if (!ok) return NULL;                           /* no memory for a page here: the process has other worries */
    m = 0;
    for (uint32_t k = 0; k < n; k++) if ((list[k] & 3) >= lo && (list[k] & 3) <= hi) j->off[m++] = list[k] & ~3u;
    return j;
}
static bool ahead_go(ahead_job *j)
{
    int at = -1, more = j->writing;
    pthread_t th;
    pthread_attr_t a;
    pthread_mutex_lock(&ahead_lock);
    for (int k = 0; k < (int)(sizeof ahead_now / sizeof *ahead_now) && at < 0; k++) if (!ahead_now[k]) { at = k; __atomic_store_n(&ahead_now[k], j, __ATOMIC_RELEASE); }
    pthread_mutex_unlock(&ahead_lock);
    if (at < 0) return false;
    pthread_attr_init(&a);
    pthread_attr_setdetachstate(&a, PTHREAD_CREATE_DETACHED);
    pthread_attr_set_qos_class_np(&a, QOS_CLASS_USER_INITIATED, 0);
    for (int k = 0; k < more; k++)
        if (pthread_create(&th, &a, ahead_thread, j)) {      /* the others do its part; none at all: this one does it */
            if (k) { __atomic_sub_fetch(&j->linking, more - k, __ATOMIC_ACQ_REL); __atomic_sub_fetch(&j->writing, more - k, __ATOMIC_ACQ_REL); }
            else { j->linking = j->writing = 1; (void)ahead_thread(j); }
            break;
        }
    pthread_attr_destroy(&a);
    return true;
}
/* An image is mapped, checked and listed; its imports are not bound yet (macho.c) */
static void ahead_image(hao_image *im)
{
    if (ahead_port == FILEPORT_NULL || !hao_use_jit || !im->has_uuid || im->generated || !hao_jit_init()) return;
    pthread_t th;
    if (seen_on && !__atomic_exchange_n(&ahead_recording, true, __ATOMIC_ACQ_REL) && !pthread_create(&th, NULL, ahead_recorder, NULL)) pthread_detach(th);
    uint32_t n = 0;
    const uint32_t *off = ahead_list ? ahead_image_list(ahead_list, ahead_words, im->uuid, &n) : NULL;
    if (!off || n < AHEAD_MIN || n > AHEAD_MAX) return;
    for (uint32_t k = 1; k < n; k++) if ((off[k] & ~3u) <= (off[k - 1] & ~3u)) return;
    long cpus = sysconf(_SC_NPROCESSORS_ONLN) / 2;
    int more = cpus < 1 ? 0 : cpus > AHEAD_THREADS ? AHEAD_THREADS : (int)cpus;
    if (!more) return;
    bool ok = true;
    hao_crit_enter();
    pthread_mutex_lock(&jit_lock);
    if (!im->jit_slot) {                            /* as in translate */
        uint8_t *slot = cache_alloc(16);
        if (slot && hao_wx_write(slot, &im->base, 8)) __atomic_store_n(&im->jit_slot, slot, __ATOMIC_RELEASE);
        else ok = false;
    }
    pthread_mutex_unlock(&jit_lock);
    hao_crit_leave();
    if (!ok) return;
    ahead_job *best = ahead_new(im, off, n, 2, 3, more), *rest = ahead_new(im, off, n, 1, 1, more);
    if (best) best->then = rest;
    if (!best && !rest) return;
    __atomic_store_n(&im->ahead_busy, true, __ATOMIC_RELEASE);
    if (!ahead_go(best ? best : rest)) __atomic_store_n(&im->ahead_busy, false, __ATOMIC_RELEASE);
}
