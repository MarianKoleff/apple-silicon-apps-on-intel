/*
 * LOCAL ADDITION: an update the app has downloaded for itself.
 *
 * The new version has ARM code only, so it is of no use in the place of the converted app. It is copied (a clone, no space) and
 * handed to "App Update Saver" (converter/AppUpdateSaver.swift), which checks that it is a newer version from the maker of this
 * app and puts it in the Downloads folder, ready to be converted. Two moments give it away:
 *
 * Squirrel.Mac (Electron apps) unpacks the new version and asks macOS whether it was signed by the same maker as the running
 * app. A converted app is signed on this Mac, so the answer is always no, and Squirrel deletes the new version. The answer stays.
 *
 * Others ask nobody: they check the maker's key or signature on the download and exchange the two apps themselves, with renamex_np
 * (Tauri; Google's own through FileManager.replaceItemAt) or by moving the app away and the new one into its place. That
 * must not happen: the call that would put a version without our runtime in the app's place is refused, and an app that was
 * moved away comes back. src/app_move.c shows every rename of the process to app_move here.
 * Refused with EBUSY: after a permission error the updater would ask for an administrator's password and do it as root.
 */
#include "../include/hao/app_move.h"
#include "../include/hao/runtime.h"
#include "../include/hao/bridge.h"
#include "../include/hao/dlsym_once.h"
#include <CoreFoundation/CoreFoundation.h>
#include <dlfcn.h>
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <pthread.h>
#include <signal.h>
#include <spawn.h>
#include <stdatomic.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <copyfile.h>
#include <sys/clonefile.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>

enum { REQUIREMENT_FAILED = -67050 };   /* errSecCSReqFailed */
#define SUPPORT "Library/Application Support/Intel-Hao-Xcode27"

/* The converted app this process belongs to (the one whose HaoRuntime it uses, also for a helper app inside), and the saver */
static char app[PATH_MAX], saver[PATH_MAX];
static bool converted;
static void look_around(void)
{
    static const char inside[] = ".app/Contents/MacOS/HaoRuntime/";
    char real[PATH_MAX];
    Dl_info di;
    if (!dladdr((const void *)(uintptr_t)&look_around, &di) || !di.dli_fname || !realpath(di.dli_fname, real)) return;
    char *at = strstr(real, inside);
    if (!at || strchr(at + sizeof inside - 1, '/')) return;
    snprintf(app, sizeof app, "%.*s", (int)(at + 4 - real), real);
    snprintf(saver, sizeof saver, "%.*sconverter/kit/bin/App Update Saver", (int)(at + sizeof inside - 1 - real), real);
    converted = true;
}
static bool in_converted_app(void)
{
    static pthread_once_t once = PTHREAD_ONCE_INIT;
    pthread_once(&once, look_around);
    return converted;
}

static CFTypeRef info_of(const char *bundle, const char *key)
{
    CFTypeRef (*in)(CFDictionaryRef, const void *) = (CFTypeRef (*)(CFDictionaryRef, const void *))HAO_DLSYM("CFDictionaryGetValue");
    CFURLRef (*url)(CFAllocatorRef, const UInt8 *, CFIndex, Boolean) = (CFURLRef (*)(CFAllocatorRef, const UInt8 *, CFIndex, Boolean))HAO_DLSYM("CFURLCreateFromFileSystemRepresentation");
    CFDictionaryRef (*info)(CFURLRef) = (CFDictionaryRef (*)(CFURLRef))HAO_DLSYM("CFBundleCopyInfoDictionaryInDirectory");
    CFStringRef (*string)(CFAllocatorRef, const char *, CFStringEncoding) = (CFStringRef (*)(CFAllocatorRef, const char *, CFStringEncoding))HAO_DLSYM("CFStringCreateWithCString");
    CFTypeRef (*retain)(CFTypeRef) = (CFTypeRef (*)(CFTypeRef))HAO_DLSYM("CFRetain");
    void (*drop)(CFTypeRef) = (void (*)(CFTypeRef))HAO_DLSYM("CFRelease");
    if (!in || !url || !info || !string || !retain || !drop) return NULL;
    CFTypeRef v = NULL;
    CFURLRef u = url(NULL, (const UInt8 *)bundle, (CFIndex)strlen(bundle), true);
    CFDictionaryRef d = u ? info(u) : NULL;
    CFStringRef k = string(NULL, key, kCFStringEncodingUTF8);
    if (d && k && (v = in(d, k))) retain(v);
    if (k) drop(k);
    if (d) drop(d);
    if (u) drop(u);
    return v;
}
static bool same_info(const char *a, const char *b, const char *key)
{
    Boolean (*equal)(CFTypeRef, CFTypeRef) = (Boolean (*)(CFTypeRef, CFTypeRef))HAO_DLSYM("CFEqual");
    void (*drop)(CFTypeRef) = (void (*)(CFTypeRef))HAO_DLSYM("CFRelease");
    CFTypeRef x = info_of(a, key), y = info_of(b, key);
    bool same = x && y && equal && equal(x, y);
    if (x && drop) drop(x);
    if (y && drop) drop(y);
    return same;
}

/* NEW: the folder of the new version, which may have any name */
static void keep_update(const char *new)
{
    static atomic_uint count;
    char folder[PATH_MAX], copy[PATH_MAX], name[NAME_MAX + 1];
    const char *home = getenv("HOME");
    size_t n = strlen(new);
    if (!home || access(saver, X_OK) || same_info(app, new, "CFBundleVersion")) return;
    if (n > 4 && !strcmp(new + n - 4, ".app")) snprintf(name, sizeof name, "%s", strrchr(new, '/') + 1);
    else {
        snprintf(name, sizeof name, "%s", strrchr(app, '/') + 1);
        char *second = strstr(name, " (converted).app");   /* prepare-app.sh: beside the original it had to take another name */
        if (second) memcpy(second, ".app", 5);
    }
    if (snprintf(folder, sizeof folder, "%s/" SUPPORT "/updates", home) >= (int)sizeof folder) return;
    mkdir(folder, 0700);
    if (snprintf(folder, sizeof folder, "%s/" SUPPORT "/updates/new.%d.%u", home, (int)getpid(), atomic_fetch_add(&count, 1)) >= (int)sizeof folder ||
        snprintf(copy, sizeof copy, "%s/%s", folder, name) >= (int)sizeof copy || mkdir(folder, 0700)) return;
    if (clonefile(new, copy, 0) && (errno != EXDEV || copyfile(new, copy, NULL, COPYFILE_ALL | COPYFILE_RECURSIVE))) {   /* an app on another disk: a real copy */
        HAO_LOG(1, "update not kept: %s: %s\n", new, strerror(errno));
        rmdir(folder);
        return;
    }
    char h[PATH_MAX + 8];
    snprintf(h, sizeof h, "HOME=%s", home);
    char *const av[] = {saver, (char *)"unpacked", app, copy, NULL};
    char *const ev[] = {h, (char *)"PATH=/usr/bin:/bin:/usr/sbin:/sbin", NULL};
    posix_spawnattr_t sa;
    pid_t pid;
    if (posix_spawnattr_init(&sa)) return;
    sigset_t none, dfl;
    sigemptyset(&none);
    sigfillset(&dfl);
    posix_spawnattr_setsigmask(&sa, &none);
    posix_spawnattr_setsigdefault(&sa, &dfl);
    posix_spawnattr_setflags(&sa, POSIX_SPAWN_SETSIGMASK | POSIX_SPAWN_SETSIGDEF | POSIX_SPAWN_CLOEXEC_DEFAULT);
    int e = posix_spawn(&pid, saver, NULL, &sa, av, ev), status;
    posix_spawnattr_destroy(&sa);
    if (!e) while (waitpid(pid, &status, 0) < 0 && errno == EINTR) { }   /* it goes on by itself in a process of its own */
}

static void keep_refused(const void *code)
{
    int (*path_of)(const void *, uint32_t, CFURLRef *) = (int (*)(const void *, uint32_t, CFURLRef *))HAO_DLSYM("SecCodeCopyPath");
    Boolean (*bytes)(CFURLRef, Boolean, UInt8 *, CFIndex) = (Boolean (*)(CFURLRef, Boolean, UInt8 *, CFIndex))HAO_DLSYM("CFURLGetFileSystemRepresentation");
    void (*drop)(CFTypeRef) = (void (*)(CFTypeRef))HAO_DLSYM("CFRelease");
    char given[PATH_MAX], new[PATH_MAX];
    CFURLRef url = NULL;
    if (!code || !path_of || !bytes || !drop || !in_converted_app() || path_of(code, 0, &url) || !url) return;
    bool ok = bytes(url, true, (UInt8 *)given, sizeof given) && realpath(given, new);
    drop(url);
    size_t n = ok ? strlen(new) : 0;
    if (n > 4 && !strcmp(new + n - 4, ".app") && strcmp(new, app) && same_info(app, new, "CFBundleIdentifier")) keep_update(new);
}

/* OSStatus SecStaticCodeCheckValidity(code, flags, requirement), ...WithErrors(code, flags, requirement, errors): ARG 1 */
void hao_trap_code_check(hao_thread *t, uint64_t arg)
{
    hao_cpu *c = &t->cpu;
    const void *code = (const void *)(uintptr_t)c->x[0], *requirement = (const void *)(uintptr_t)c->x[2];
    int (*check)(const void *, uint32_t, const void *) = (int (*)(const void *, uint32_t, const void *))HAO_DLSYM("SecStaticCodeCheckValidity");
    int (*check_errors)(const void *, uint32_t, const void *, void *) = (int (*)(const void *, uint32_t, const void *, void *))HAO_DLSYM("SecStaticCodeCheckValidityWithErrors");
    int r = arg ? check_errors(code, (uint32_t)c->x[1], requirement, (void *)(uintptr_t)c->x[3]) : check(code, (uint32_t)c->x[1], requirement);
    if (r == REQUIREMENT_FAILED && requirement) keep_refused(code);
    c->x[0] = (uint32_t)r;
}

/* --- moving apps about */

/* The path without links in its folders; the last name need not exist */
static bool resolved(int folder, const char *path, char out[PATH_MAX])
{
    char dir[PATH_MAX], real[PATH_MAX];
    if (!path || !*path) return false;
    if (folder != AT_FDCWD && *path != '/') {
        char base[PATH_MAX];
        if (fcntl(folder, F_GETPATH, base) || snprintf(dir, sizeof dir, "%s/%s", base, path) >= (int)sizeof dir) return false;
    } else if (snprintf(dir, sizeof dir, "%s", path) >= (int)sizeof dir) return false;
    size_t n = strlen(dir);
    while (n > 1 && dir[n - 1] == '/') dir[--n] = 0;
    char *slash = strrchr(dir, '/');
    const char *name = slash ? slash + 1 : dir;
    if (slash == dir) snprintf(real, sizeof real, "%s", "");
    else {
        if (slash) *slash = 0;
        if (!realpath(slash ? dir : ".", real)) return false;
    }
    return snprintf(out, PATH_MAX, "%s/%s", real, name) < PATH_MAX;
}
/* Is this path the app itself, or the folder Contents in it (some updaters exchange only that)? */
static bool is_app(const char *path, bool *contents)
{
    size_t n = strlen(app);
    *contents = !strncmp(path, app, n) && !strcmp(path + n, "/Contents");
    return *contents || !strcmp(path, app);
}
static bool ends_in(const char *path, size_t n, const char *name)
{
    size_t k = strlen(name);
    return n >= k && !strncmp(path + n - k, name, k) && (n == k || path[n - k - 1] == '/');
}
static bool may_be_app(const char *path)   /* quick, for the many renames that have nothing to do with it */
{
    size_t n = path ? strlen(path) : 0;
    while (n > 1 && path[n - 1] == '/') n--;
    return ends_in(path, n, strrchr(app, '/') + 1) || ends_in(path, n, "Contents");
}

/* Called for every rename in this process (app_move.c). Its own renames come here too and pass. */
static bool app_move(int ffd, const char *from, int tfd, const char *to, unsigned flags, int *answer)
{
    static pthread_mutex_t lock = PTHREAD_MUTEX_INITIALIZER;
    static char away[PATH_MAX];              /* where the app has moved itself to */
    static bool refused;
    static _Atomic(pthread_t) inside;        /* the thread that has the lock */
    if (atomic_load(&inside) == pthread_self() || !(may_be_app(from) || may_be_app(to))) return false;
    int before = errno;
    char f[PATH_MAX], g[PATH_MAX], new[PATH_MAX];
    bool out = false, in = false, only_contents = false, x;
    if (resolved(ffd, from, f) && resolved(tfd, to, g)) {
        out = is_app(f, &x);
        only_contents = out && x;
        in = is_app(g, &x);
        if (in) only_contents = x;
        if (in && out) in = out = false;
    }
    if (!in && !out) {
        errno = before;
        return false;
    }
    pthread_mutex_lock(&lock);
    atomic_store(&inside, pthread_self());
    int r, e = 0;
    const char *other = in ? f : g;          /* the side that is not the app's place */
    char runtime[PATH_MAX];
    snprintf(new, sizeof new, "%s", other);
    size_t n = strlen(new);
    if (only_contents && n > 9 && !strcmp(new + n - 9, "/Contents")) new[n - 9] = 0;
    snprintf(runtime, sizeof runtime, "%s/Contents/MacOS/HaoRuntime", new);
    /* what would lie in the app's place afterwards is this app without our runtime: a new version */
    bool arrives = (in || (flags & RENAME_SWAP)) && access(runtime, F_OK) && same_info(*away ? away : app, new, "CFBundleIdentifier");
    if (arrives) {
        if (*away) {                         /* it comes back first */
            if (renamex_np(away, app, RENAME_EXCL)) fprintf(stderr, "hao: the app could not be put back from %s: %s\n", away, strerror(errno));
            else *away = 0;
        }
        if (!refused) keep_update(new);
        refused = true;
        r = -1;
        e = EBUSY;
    } else if (out && refused && !(flags & RENAME_SWAP)) {
        r = -1;                              /* the second way of the same updater */
        e = EBUSY;
    } else {
        errno = before;
        r = renameatx_np(ffd, from, tfd, to, flags);
        e = errno;
        if (!r && out && !only_contents && !(flags & RENAME_SWAP)) snprintf(away, sizeof away, "%s", g);
        if (!r && in) *away = 0;
    }
    atomic_store(&inside, NULL);
    pthread_mutex_unlock(&lock);
    *answer = r;
    errno = e;
    return true;
}

void hao_app_update_init(void)
{
    void (*set)(hao_app_move_fn) = (void (*)(hao_app_move_fn))HAO_DLSYM("hao_identity_set_app_move");
    if (set && in_converted_app()) set(app_move);
}
