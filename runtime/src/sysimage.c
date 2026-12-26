/* LOCAL ADDITION: which system library an address belongs to. Binding an app's imports asks that several times for each of thousands of
 * functions, and dyld goes through its list of hundreds of images each time (dladdr through the symbols as well): a fifth of the time
 * before an app's first instruction. Images of the shared cache are never unloaded, so what was found once is kept: every segment
 * of the image, in one sorted array. */
#include <pthread.h>
#include <sys/mman.h>
#include <string.h>
#include "hao/runtime.h"
#include "hao/sysimage.h"
#include <mach-o/dyld.h>
#include <mach-o/nlist.h>
#undef dladdr

extern const struct mach_header *dyld_image_header_containing_address(const void *addr);
extern const char *dyld_image_path_containing_address(const void *addr);
extern const void *_dyld_get_shared_cache_range(size_t *length);

typedef struct { uint64_t lo, hi; uint32_t image; } seg;
static pthread_mutex_t lock = PTHREAD_MUTEX_INITIALIZER;
static seg *segs;
static uint32_t nsegs, capsegs, nimages, capimages;
static hao_sysimage *images;
/* The symbols of an image dladdr was asked about often, by address: dyld goes through all of them each time (tens of thousands in
 * AppKit or libswiftCore), and every function the app calls for the first time is asked for by name several times. */
typedef struct { uint32_t off, name; uint8_t sect; } sym;            /* off: from the image's header */
typedef struct { const struct mach_header *header; const char *strings; sym *s; uint32_t n, asked; bool none; } symbols;
static symbols *syms;                                                /* one per image, the same index */
enum { SYMS_AFTER = 4, SYMS_MIN = 64 };

/* Never malloc: an app's own allocator answers that, with the lock held, and it may ask for a symbol itself (tests/zone2.m hung). */
static void *pages(size_t n)
{
    void *p = mmap(NULL, n, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANON, -1, 0);
    return p == MAP_FAILED ? NULL : p;
}
static void *grown(const void *old, size_t used, size_t n)
{
    void *p = pages(n);
    if (p && used) { memcpy(p, old, used); munmap((void *)(uintptr_t)old, used); }
    return p;
}
static bool find(uint64_t a, hao_sysimage *out)
{
    uint32_t lo = 0, hi = nsegs;
    while (lo < hi) {
        uint32_t mid = lo + (hi - lo) / 2;
        if (segs[mid].hi <= a) lo = mid + 1; else hi = mid;
    }
    if (lo == nsegs || a < segs[lo].lo) return false;
    *out = images[segs[lo].image];
    return true;
}
static void add(const struct mach_header_64 *mh, const char *path)
{
    for (uint32_t k = 0; k < nimages; k++) if (images[k].header == (const struct mach_header *)mh) return;
    if (nimages == capimages) {
        uint32_t c = capimages ? 2 * capimages : 256;
        hao_sysimage *m = grown(images, nimages * sizeof *m, c * sizeof *m);
        if (!m) return;
        images = m;
        symbols *y = grown(syms, nimages * sizeof *y, c * sizeof *y);
        if (!y) { capimages = 0; nimages = 0; nsegs = 0; return; }   /* start over */
        syms = y;
        capimages = c;
    }
    syms[nimages] = (symbols){(const struct mach_header *)mh, NULL, NULL, 0, 0, false};
    hao_sysimage *im = &images[nimages];
    *im = (hao_sysimage){(const struct mach_header *)mh, path, 0, 0, false};
    uint64_t slide = 0;
    const uint8_t *lc = (const uint8_t *)(mh + 1);
    for (uint32_t k = 0; k < mh->ncmds; k++, lc += ((const struct load_command *)(const void *)lc)->cmdsize) {
        const struct segment_command_64 *sg = (const void *)lc;
        if (sg->cmd == LC_SEGMENT_64 && !strncmp(sg->segname, "__TEXT", 16)) {
            slide = (uint64_t)(uintptr_t)mh - sg->vmaddr;
            im->text_lo = (uint64_t)(uintptr_t)mh;
            im->text_hi = im->text_lo + sg->vmsize;
            im->exec = sg->initprot & VM_PROT_EXECUTE;
        }
    }
    if (!im->text_hi) return;
    lc = (const uint8_t *)(mh + 1);
    for (uint32_t k = 0; k < mh->ncmds; k++, lc += ((const struct load_command *)(const void *)lc)->cmdsize) {
        const struct segment_command_64 *sg = (const void *)lc;
        if (sg->cmd != LC_SEGMENT_64 || !sg->vmsize || !strncmp(sg->segname, "__LINKEDIT", 16)) continue;     /* all share that one */
        if (nsegs == capsegs) {
            uint32_t c = capsegs ? 2 * capsegs : 1024;
            seg *m = grown(segs, nsegs * sizeof *m, c * sizeof *m);
            if (!m) return;
            segs = m;
            capsegs = c;
        }
        seg s = {sg->vmaddr + slide, sg->vmaddr + slide + sg->vmsize, nimages};
        uint32_t at = nsegs;
        while (at && segs[at - 1].lo > s.lo) at--;
        if ((at < nsegs && segs[at].lo < s.hi) || (at && segs[at - 1].hi > s.lo)) continue;     /* never one over another */
        memmove(&segs[at + 1], &segs[at], (nsegs - at) * sizeof *segs);
        segs[at] = s;
        nsegs++;
    }
    nimages++;
}
bool hao_sysimage_at(uint64_t a, hao_sysimage *out)
{
    static uint64_t cache_lo, cache_size = 1;
    uint64_t size = __atomic_load_n(&cache_size, __ATOMIC_ACQUIRE);
    if (size == 1) {
        size_t n = 0;
        cache_lo = (uint64_t)(uintptr_t)_dyld_get_shared_cache_range(&n);
        size = cache_lo ? n : 0;
        __atomic_store_n(&cache_size, size, __ATOMIC_RELEASE);
    }
    if (a - cache_lo >= size) return false;
    hao_crit_enter();
    pthread_mutex_lock(&lock);
    bool ok = find(a, out);
    pthread_mutex_unlock(&lock);
    hao_crit_leave();
    if (ok) return true;
    /* dyld has locks of its own: without ours */
    const struct mach_header *h = dyld_image_header_containing_address((const void *)(uintptr_t)a);
    if (!h || h->magic != MH_MAGIC_64 || (uint64_t)(uintptr_t)h - cache_lo >= size) return false;
    const char *path = dyld_image_path_containing_address(h);
    hao_crit_enter();
    pthread_mutex_lock(&lock);
    add((const struct mach_header_64 *)h, path);
    ok = find(a, out);
    pthread_mutex_unlock(&lock);
    hao_crit_leave();
    return ok;
}
/* The defined symbols in the order dyld asks them (the external ones first), sorted by address; of several at one address the first
 * stays the one that is answered. */
static bool collect(symbols *y)
{
    const struct mach_header_64 *mh = (const struct mach_header_64 *)(const void *)y->header;
    const struct symtab_command *st = NULL;
    const struct dysymtab_command *dy = NULL;
    uint64_t text = 0, le_vm = 0, le_off = 0;
    const uint8_t *lc = (const uint8_t *)(mh + 1);
    for (uint32_t k = 0; k < mh->ncmds; k++, lc += ((const struct load_command *)(const void *)lc)->cmdsize) {
        const struct segment_command_64 *sg = (const void *)lc;
        if (sg->cmd == LC_SYMTAB) st = (const void *)lc;
        else if (sg->cmd == LC_DYSYMTAB) dy = (const void *)lc;
        else if (sg->cmd == LC_SEGMENT_64 && !strncmp(sg->segname, "__TEXT", 16)) text = sg->vmaddr;
        else if (sg->cmd == LC_SEGMENT_64 && !strncmp(sg->segname, "__LINKEDIT", 16)) { le_vm = sg->vmaddr; le_off = sg->fileoff; }
    }
    if (!st || !dy || !text || !le_vm || st->symoff < le_off || st->stroff < le_off) return false;
    uint64_t le = (uint64_t)(uintptr_t)mh - text + le_vm - le_off;
    const struct nlist_64 *nl = (const void *)(uintptr_t)(le + st->symoff);
    uint32_t total = dy->nextdefsym + dy->nlocalsym, n = 0;
    if (total < SYMS_MIN || total > 1u << 22 || dy->iextdefsym + dy->nextdefsym > st->nsyms || dy->ilocalsym + dy->nlocalsym > st->nsyms) return false;
    const size_t bytes = total * sizeof(sym);
    sym *a = pages(bytes), *b = pages(bytes);
    if (!a || !b) { if (a) munmap(a, bytes); if (b) munmap(b, bytes); return false; }
    for (int pass = 0; pass < 2; pass++) {
        uint32_t from = pass ? dy->ilocalsym : dy->iextdefsym, count = pass ? dy->nlocalsym : dy->nextdefsym;
        for (uint32_t k = from; k < from + count; k++) {
            if ((nl[k].n_type & N_TYPE) != N_SECT || (nl[k].n_type & N_STAB) || nl[k].n_value < text || nl[k].n_value - text > UINT32_MAX) continue;
            a[n++] = (sym){(uint32_t)(nl[k].n_value - text), nl[k].n_un.n_strx, nl[k].n_sect};
        }
    }
    for (int shift = 0; shift < 32; shift += 8) {                    /* stable, so dyld's order stays among equals */
        uint32_t at[257] = {0};
        for (uint32_t k = 0; k < n; k++) at[((a[k].off >> shift) & 255) + 1]++;
        for (int k = 0; k < 256; k++) at[k + 1] += at[k];
        for (uint32_t k = 0; k < n; k++) b[at[(a[k].off >> shift) & 255]++] = a[k];
        sym *x = a; a = b; b = x;
    }
    munmap(b, bytes);
    y->strings = (const char *)(uintptr_t)(le + st->stroff);
    y->s = a;
    y->n = n;
    return true;
}
static uint8_t section_at(const struct mach_header_64 *mh, uint64_t off)
{
    uint64_t text = 0;
    uint8_t n = 0;
    const uint8_t *lc = (const uint8_t *)(mh + 1);
    for (int pass = 0; pass < 2; pass++) {
        lc = (const uint8_t *)(mh + 1);
        for (uint32_t k = 0; k < mh->ncmds; k++, lc += ((const struct load_command *)(const void *)lc)->cmdsize) {
            const struct segment_command_64 *sg = (const void *)lc;
            if (sg->cmd != LC_SEGMENT_64) continue;
            if (!pass) { if (!strncmp(sg->segname, "__TEXT", 16)) { text = sg->vmaddr; break; } continue; }
            const struct section_64 *s = (const void *)(sg + 1);
            for (uint32_t i = 0; i < sg->nsects; i++) {
                n++;
                if (text + off >= s[i].addr && text + off < s[i].addr + s[i].size) return n;
            }
        }
    }
    return 0;
}
/* 1: answered; 0: ask dyld */
static int symbol_at(const hao_sysimage *im, uint64_t a, Dl_info *info)
{
    int answered = 0;
    uint64_t off = a - im->text_lo;
    if (a < im->text_lo || a >= im->text_hi || !off) return 0;
    hao_crit_enter();
    pthread_mutex_lock(&lock);
    symbols *y = NULL;
    for (uint32_t lo = 0, hi = nsegs; lo < hi;) {
        uint32_t mid = lo + (hi - lo) / 2;
        if (segs[mid].hi <= a) lo = mid + 1; else hi = mid;
        if (lo >= hi && lo < nsegs) y = &syms[segs[lo].image];
    }
    if (y && !y->s && !y->none && ++y->asked >= SYMS_AFTER) y->none = !collect(y);
    if (y && y->s) {
        uint32_t lo = 0, hi = y->n;
        while (lo < hi) {                                            /* the first symbol above it */
            uint32_t mid = lo + (hi - lo) / 2;
            if (y->s[mid].off <= off) lo = mid + 1; else hi = mid;
        }
        uint8_t sect = section_at((const struct mach_header_64 *)(const void *)im->header, off);
        while (lo && sect && y->s[lo - 1].sect != sect) lo--;
        *info = (Dl_info){im->path, (void *)(uintptr_t)im->text_lo, NULL, NULL};
        if (lo && sect) {
            const sym *s = &y->s[lo - 1];
            while (s > y->s && s[-1].off == s->off && s[-1].sect == sect) s--;
            const char *name = y->strings + s->name;
            info->dli_sname = name[0] == '_' ? name + 1 : name;
            info->dli_saddr = (void *)(uintptr_t)(im->text_lo + s->off);
        }
        answered = 1;
    }
    pthread_mutex_unlock(&lock);
    hao_crit_leave();
    return answered;
}
int hao_sys_dladdr(const void *a, Dl_info *info)
{
    hao_sysimage s;
    if (hao_sysimage_at((uint64_t)(uintptr_t)a, &s) && symbol_at(&s, (uint64_t)(uintptr_t)a, info)) return 1;
    return dladdr(a, info);
}
const struct mach_header *hao_image_header_at(const void *a)
{
    hao_sysimage s;
    return hao_sysimage_at((uint64_t)(uintptr_t)a, &s) ? s.header : dyld_image_header_containing_address(a);
}
const char *hao_image_path_at(const void *a)
{
    hao_sysimage s;
    return hao_sysimage_at((uint64_t)(uintptr_t)a, &s) ? s.path : dyld_image_path_containing_address(a);
}

/* Libraries that pass on others (SwiftUI, AVFoundation, libSystem): dlsym with such a handle asks each of its dependencies in turn,
 * theirs too, 0.1 ms a name, and an app has more than a thousand such names. When dyld binds an app of its own, only the library and
 * those it re-exports are asked (the linker saw no other), and so it is here. */
enum { LIBS_MAX = 1024, PASSED_MAX = 4096 };
typedef struct { const char *path; const struct mach_header_64 *mh; const uint8_t *trie, *trie_end; void *handle; uint32_t first, n; bool parsed; } lib;
static struct { lib v[LIBS_MAX]; uint16_t passed[PASSED_MAX], slot[2 * LIBS_MAX]; uint32_t nlibs, npassed; } *libs;

/* The entry of the library at PATH, -1: none can be had. With the lock, given up while dyld is asked. */
static int lib_at(const char *path)
{
    uint32_t h = 5381;
    for (const char *c = path; *c; c++) h = h * 33 + (uint8_t)*c;
    uint32_t at = h % (2 * LIBS_MAX);
    if (!libs && !(libs = pages(sizeof *libs))) return -1;
    for (; libs->slot[at]; at = (at + 1) % (2 * LIBS_MAX)) if (!strcmp(libs->v[libs->slot[at] - 1].path, path)) return libs->slot[at] - 1;
    pthread_mutex_unlock(&lock);
    const struct mach_header *mh = NULL;
    const char *name = NULL;
    for (uint32_t k = 0, n = _dyld_image_count(); k < n && !mh; k++) {
        name = _dyld_get_image_name(k);
        if (name && !strcmp(name, path)) mh = _dyld_get_image_header(k);
    }
    hao_sysimage im;
    bool ours = mh && hao_sysimage_at((uint64_t)(uintptr_t)mh, &im) && im.header == mh;      /* the shared cache's: never unloaded */
    pthread_mutex_lock(&lock);
    if (!ours || libs->nlibs == LIBS_MAX) return -1;
    for (at = h % (2 * LIBS_MAX); libs->slot[at]; at = (at + 1) % (2 * LIBS_MAX)) if (!strcmp(libs->v[libs->slot[at] - 1].path, path)) return libs->slot[at] - 1;
    libs->v[libs->nlibs] = (lib){im.path, (const struct mach_header_64 *)(const void *)mh, NULL, NULL, NULL, 0, 0, false};
    libs->slot[at] = (uint16_t)++libs->nlibs;
    return (int)libs->nlibs - 1;
}
static bool parse(int k)
{
    lib *l = &libs->v[k];
    if (l->parsed) return true;
    uint64_t text = 0, le_vm = 0, le_off = 0, off = 0, size = 0;
    const char *re[256];
    uint32_t n = 0;
    const uint8_t *lc = (const uint8_t *)(l->mh + 1);
    for (uint32_t i = 0; i < l->mh->ncmds; i++, lc += ((const struct load_command *)(const void *)lc)->cmdsize) {
        const struct load_command *c = (const void *)lc;
        if (c->cmd == LC_SEGMENT_64) {
            const struct segment_command_64 *sg = (const void *)lc;
            if (!strncmp(sg->segname, "__TEXT", 16)) text = sg->vmaddr;
            else if (!strncmp(sg->segname, "__LINKEDIT", 16)) { le_vm = sg->vmaddr; le_off = sg->fileoff; }
        } else if (c->cmd == LC_DYLD_EXPORTS_TRIE) {
            off = ((const struct linkedit_data_command *)(const void *)lc)->dataoff;
            size = ((const struct linkedit_data_command *)(const void *)lc)->datasize;
        } else if (c->cmd == LC_DYLD_INFO || c->cmd == LC_DYLD_INFO_ONLY) {
            off = ((const struct dyld_info_command *)(const void *)lc)->export_off;
            size = ((const struct dyld_info_command *)(const void *)lc)->export_size;
        } else if (c->cmd == LC_REEXPORT_DYLIB && n < 256) re[n++] = (const char *)lc + ((const struct dylib_command *)(const void *)lc)->dylib.name.offset;
    }
    if (!text || !le_vm || (size && off < le_off)) return false;
    uint16_t to[256];
    for (uint32_t i = 0; i < n; i++) {
        int d = lib_at(re[i]);                                       /* gives up the lock: L's own entry is written below */
        if (d < 0) return false;
        to[i] = (uint16_t)d;
    }
    if (l->parsed) return true;
    if (libs->npassed + n > PASSED_MAX) return false;
    if (size) {
        l->trie = (const uint8_t *)(uintptr_t)((uint64_t)(uintptr_t)l->mh - text + le_vm + (off - le_off));
        l->trie_end = l->trie + size;
    }
    l->first = libs->npassed;
    l->n = n;
    memcpy(&libs->passed[libs->npassed], to, n * sizeof *to);
    libs->npassed += n;
    l->parsed = true;
    return true;
}
static uint64_t uleb(const uint8_t **p, const uint8_t *end)
{
    uint64_t v = 0;
    for (unsigned shift = 0; *p < end; shift += 7) {
        uint8_t b = *(*p)++;
        if (shift < 64) v |= (uint64_t)(b & 0x7f) << shift;
        if (!(b & 0x80)) break;
    }
    return v;
}
static bool in_trie(const lib *l, const char *name)
{
    const uint8_t *p = l->trie, *end = l->trie_end;
    for (unsigned depth = 0; p && p < end && depth < 4096; depth++) {
        uint64_t terminal = uleb(&p, end);
        if (!*name) return terminal != 0;
        if (terminal > (uint64_t)(end - p)) return false;
        p += terminal;
        if (p >= end) return false;
        unsigned children = *p++;
        const uint8_t *next = NULL;
        while (children-- && !next) {
            const char *n = name;
            bool fits = true;
            for (; p < end && *p; p++) if (fits && *n++ != (char)*p) fits = false;
            if (p >= end) return false;
            p++;
            uint64_t at = uleb(&p, end);
            if (fits) { next = l->trie + at; name = n; }
        }
        p = next;
    }
    return false;
}
static int provider(int k, const char *name, int depth)              /* the library with NAME, -1 none, -2 not to be told */
{
    if (depth > 12 || !parse(k)) return -2;
    if (in_trie(&libs->v[k], name)) return k;
    for (uint32_t i = 0; i < libs->v[k].n; i++) {
        int r = provider(libs->passed[libs->v[k].first + i], name, depth + 1);
        if (r != -1) return r;
    }
    return -1;
}
void *hao_reexport_handle(const char *path, const char *name)
{
    if (!path || path[0] != '/') return NULL;
    void *handle = NULL;
    const char *from = NULL;
    hao_crit_enter();
    pthread_mutex_lock(&lock);
    int k = lib_at(path), r = k >= 0 && parse(k) && libs->v[k].n ? provider(k, name, 0) : -1;
    if (r >= 0 && r != k && !(handle = libs->v[r].handle)) from = libs->v[r].path;
    pthread_mutex_unlock(&lock);
    hao_crit_leave();
    if (!from || !(handle = dlopen(from, RTLD_LAZY | RTLD_NOLOAD))) return handle;
    hao_crit_enter();
    pthread_mutex_lock(&lock);
    libs->v[r].handle = handle;
    pthread_mutex_unlock(&lock);
    hao_crit_leave();
    return handle;
}
void hao_sysimage_fork_child(void) { lock = (pthread_mutex_t)PTHREAD_MUTEX_INITIALIZER; }
