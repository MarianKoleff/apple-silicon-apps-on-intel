/*
 * LOCAL ADDITION: programs with arm64 code only, started by a converted app or by a shell it started.
 *
 * This Mac's kernel refuses such a program (EBADARCH), as it would refuse the app itself before it was converted; a
 * converted app may bring or download such tools. Where the converter is installed (a "converter" link beside this
 * library, or the one under Application Support), its prepare-program.sh makes a prepared copy once, kept under
 * Application Support by the file's path, size, inode and time, and that copy is started. The caller waits for it.
 *
 * Shells: a script (#!/bin/sh) or `sh -c` runs in Apple's own Intel shell, which this library is not in, so an ARM
 * program it starts was refused (some apps start their tool servers so). macOS loads no library into its own
 * programs, but does into a copy of them: update-tools.sh keeps copies of the shells and of env, nice and nohup under
 * Application Support/Intel-Hao-Xcode27/shells, and those are started instead, with libhao_shell.dylib, whose exec
 * calls come here too. The variable that loads it is gone before the shell's main program runs.
 *
 * sandbox-exec: an app may lock its tools in with rules of its own ("deny everything but ..."). They cannot know of this
 * translator, so macOS refused it to the tool, which ended at once. arm_sandbox adds the right to read the translator and
 * Apple's ARM libraries, nothing else, and nothing to write. Only for rules given as text (-p).
 *
 * The copy lies elsewhere, but the program must hear where it was started from: a Python in an environment of its own
 * (bin/python, a link) finds its packages only so. HAO_PROGRAM tells it the path as the caller gave it; main.c checks that
 * it leads to the original of this copy, removes it, and gives it out as macOS gives out the path of an exec.
 *
 * Used by process_identity.c (libhao_identity) and shell_exec.c (libhao_shell). No malloc: a forked child may be here.
 * What cannot be prepared is started as given (the exec then fails as before).
 */
#pragma once
#include "hao/path.h"
#include <dlfcn.h>
#include <errno.h>
#include <fcntl.h>
#include <libkern/OSByteOrder.h>
#include <limits.h>
#include <mach-o/fat.h>
#include <mach-o/loader.h>
#include <signal.h>
#include <spawn.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>

#define ARM_SUPPORT "Library/Application Support/Intel-Hao-Xcode27"
#define ARM_INSERT "DYLD_INSERT_LIBRARIES="
#define ARM_PLACE "HAO_PROGRAM="

typedef struct {
    char out[PATH_MAX], line[PATH_MAX], insert[PATH_MAX + 32], place[PATH_MAX + 32];
    void *argv_map, *env_map, *rules_map;
    size_t argv_len, env_len, rules_len;
} arm_exec;

/* PATH is an executable for arm64 and not for x86_64; its real path in CANON */
static bool arm_only(const char *path, char canon[PATH_MAX])
{
    int fd = open(path, O_RDONLY | O_CLOEXEC | O_NONBLOCK);
    if (fd < 0) return false;
    union { struct mach_header_64 mh; struct fat_header fat; uint8_t b[1024]; } h;
    struct stat st;
    ssize_t n = fstat(fd, &st) == 0 && S_ISREG(st.st_mode) ? pread(fd, &h, sizeof h, 0) : -1;
    bool arm = false, intel = false;
    if (n >= (ssize_t)sizeof h.mh && h.mh.magic == MH_MAGIC_64) {
        arm = h.mh.cputype == CPU_TYPE_ARM64 && h.mh.filetype == MH_EXECUTE;
    } else if (n >= (ssize_t)sizeof h.fat && (h.fat.magic == FAT_CIGAM || h.fat.magic == FAT_CIGAM_64)) {
        bool wide = h.fat.magic == FAT_CIGAM_64;
        size_t each = wide ? sizeof(struct fat_arch_64) : sizeof(struct fat_arch);
        uint32_t count = OSSwapBigToHostInt32(h.fat.nfat_arch);
        for (uint32_t k = 0; count <= ((size_t)n - sizeof h.fat) / each && k < count; k++) {
            struct fat_arch a;
            struct fat_arch_64 b;
            struct mach_header_64 mh;
            const uint8_t *at = h.b + sizeof h.fat + k * each;
            memcpy(&a, at, sizeof a);
            if (wide) memcpy(&b, at, sizeof b);
            uint64_t off = wide ? OSSwapBigToHostInt64(b.offset) : OSSwapBigToHostInt32(a.offset);
            cpu_type_t cpu = (cpu_type_t)OSSwapBigToHostInt32((uint32_t)a.cputype);
            if (cpu == CPU_TYPE_X86_64) intel = true;
            else if (cpu == CPU_TYPE_ARM64 && pread(fd, &mh, sizeof mh, (off_t)off) == sizeof mh && mh.magic == MH_MAGIC_64 &&
                     mh.cputype == CPU_TYPE_ARM64 && mh.filetype == MH_EXECUTE) arm = true;
        }
    }
    bool r = arm && !intel && fcntl(fd, F_GETPATH, canon) == 0;
    close(fd);
    return r;
}

static bool converter_dir(char out[PATH_MAX])
{
    Dl_info di;
    char script[PATH_MAX];
    if (dladdr((const void *)(uintptr_t)&converter_dir, &di) && di.dli_fname) {
        const char *slash = strrchr(di.dli_fname, '/');
        if (slash && snprintf(out, PATH_MAX, "%.*s/converter", (int)(slash - di.dli_fname), di.dli_fname) < PATH_MAX &&
            snprintf(script, sizeof script, "%s/prepare-program.sh", out) < (int)sizeof script && access(script, R_OK) == 0) return true;
    }
    const char *home = getenv("HOME");
    return home && snprintf(out, PATH_MAX, "%s/" ARM_SUPPORT "/converter", home) < PATH_MAX &&
           snprintf(script, sizeof script, "%s/prepare-program.sh", out) < (int)sizeof script && access(script, R_OK) == 0;
}

static const char *arm_program(const char *path, char out[PATH_MAX])
{
    char canon[PATH_MAX], conv[PATH_MAX], dir[PATH_MAX], script[PATH_MAX];
    struct stat st;
    const char *home = getenv("HOME");
    if (!path || access(path, X_OK) || !arm_only(path, canon) || stat(canon, &st) || !home || !converter_dir(conv)) return path;
    uint64_t key = 0xcbf29ce484222325ull;
    for (const char *p = canon; *p; p++) key = (key ^ (uint8_t)*p) * 0x100000001b3ull;
    const uint64_t id[4] = {(uint64_t)st.st_size, (uint64_t)st.st_ino, (uint64_t)st.st_mtimespec.tv_sec, (uint64_t)st.st_mtimespec.tv_nsec};
    for (int k = 0; k < 4; k++) for (int b = 0; b < 64; b += 8) key = (key ^ (id[k] >> b & 255)) * 0x100000001b3ull;
    if (snprintf(dir, sizeof dir, "%s/" ARM_SUPPORT "/arm-programs/%016llx", home, (unsigned long long)key) >= (int)sizeof dir) return path;
    for (int attempt = 0; attempt < 2; attempt++) {
        char link[PATH_MAX];
        if (snprintf(link, sizeof link, "%s/program", dir) >= (int)sizeof link) return path;
        ssize_t n = readlink(link, out, PATH_MAX - 1);
        if (n > 0) {
            out[n] = 0;
            if (access(out, X_OK) == 0) return out;
        }
        if (attempt || snprintf(script, sizeof script, "%s/prepare-program.sh", conv) >= (int)sizeof script) return path;
        char h[PATH_MAX + 8];
        snprintf(h, sizeof h, "HOME=%s", home);
        char *const av[] = {(char *)"/bin/bash", script, canon, dir, NULL};
        char *const ev[] = {h, (char *)"PATH=/usr/bin:/bin:/usr/sbin:/sbin", NULL};
        pid_t pid;
        posix_spawnattr_t sa;
        if (posix_spawnattr_init(&sa)) return path;
        sigset_t none, dfl;
        sigemptyset(&none);
        sigfillset(&dfl);
        posix_spawnattr_setsigmask(&sa, &none);
        posix_spawnattr_setsigdefault(&sa, &dfl);
        posix_spawnattr_setflags(&sa, POSIX_SPAWN_SETSIGMASK | POSIX_SPAWN_SETSIGDEF | POSIX_SPAWN_CLOEXEC_DEFAULT);
        int e = posix_spawn(&pid, "/bin/bash", NULL, &sa, av, ev);
        posix_spawnattr_destroy(&sa);
        if (e) return path;
        int status;
        while (waitpid(pid, &status, 0) < 0 && errno == EINTR) { }
    }
    return path;
}

/* our copy of one of Apple's shells and the like, or PATH; the copy looks at argv[0], as sh and bash are one program */
static const char *arm_shell(const char *path, arm_exec *x, bool *used)
{
    static const char *const known[][2] = {
        {"/bin/sh", "bash"}, {"/bin/bash", "bash"}, {"/bin/zsh", "zsh"}, {"/bin/dash", "dash"},
        {"/usr/bin/env", "env"}, {"/usr/bin/nice", "nice"}, {"/usr/bin/nohup", "nohup"},
    };
    const char *home = getenv("HOME");
    for (size_t k = 0; path && home && k < sizeof known / sizeof *known; k++) {
        if (strcmp(path, known[k][0])) continue;
        const char *lib = x->insert + sizeof ARM_INSERT - 1;
        if (snprintf(x->insert, sizeof x->insert, ARM_INSERT "%s/" ARM_SUPPORT "/shells/libhao_shell.dylib", home) >= (int)sizeof x->insert ||
            snprintf(x->out, sizeof x->out, "%s/" ARM_SUPPORT "/shells/%s", home, known[k][1]) >= (int)sizeof x->out ||
            access(lib, R_OK) || access(x->out, X_OK)) return path;
        *used = true;
        return x->out;
    }
    return path;
}

/* appends (allow file-read* (subpath "DIR")) and the like for DIR's real path; false: does not fit, or not a path for a rule */
static bool arm_rule(char *to, size_t size, size_t *at, const char *head, const char *filter, const char *dir)
{
    char real[PATH_MAX];
    if (!hao_realpath(dir, real)) return true;   /* not there: nothing to read */
    size_t n = *at;
    int w = snprintf(to + n, size - n, "\n(allow %s (%s \"", head, filter);
    if (w < 0 || (size_t)w >= size - n) return false;
    n += (size_t)w;
    for (const char *c = real; *c; c++) {
        if ((unsigned char)*c < 32 || n + 8 > size) return false;
        if (*c == '"' || *c == '\\') to[n++] = '\\';
        to[n++] = *c;
    }
    memcpy(to + n, "\"))", 4);
    *at = n + 3;
    return true;
}

/* DIR/HaoRuntime or DIR itself holds a translator: it and the ARM libraries it names may be read */
static bool arm_runtime_rules(char *to, size_t size, size_t *at, const char *dir)
{
    char p[PATH_MAX], real[PATH_MAX];
    if (snprintf(p, sizeof p, "%s/libhao.dylib", dir) >= (int)sizeof p || access(p, R_OK)) return true;
    if (!arm_rule(to, size, at, "file-read* file-map-executable", "subpath", dir)) return false;
    if (snprintf(p, sizeof p, "%s/guest-root", dir) >= (int)sizeof p || !hao_realpath(p, real)) return true;
    if (!arm_rule(to, size, at, "file-read*", "subpath", real)) return false;
    char *slash = strrchr(real, '/');
    return !slash || snprintf(p, sizeof p, "%.*s/guest-cache", (int)(slash - real), real) >= (int)sizeof p ||
           arm_rule(to, size, at, "file-read*", "subpath", p);
}

/* sandbox-exec's arguments with those rules after the app's own, and an ARM-only program as its prepared copy; returns that program's own path */
static const char *arm_sandbox(arm_exec *x, char *const **av)
{
    char *const *a = *av;
    size_t c = 0, i = 1, rules_at = 0, two = 0;
    const char *rules = NULL;
    while (a[c]) c++;
    while (i < c && a[i][0] == '-' && a[i][1]) {   /* as getopt reads "D:f:n:p:" */
        if (!strcmp(a[i], "--")) { i++; break; }
        if (!strchr("Dfnp", a[i][1])) return NULL;
        bool own = a[i][2] != 0;
        if (!own && i + 1 >= c) return NULL;
        if (a[i][1] == 'p') { rules = own ? a[i] + 2 : a[i + 1]; rules_at = i; two = own ? 0 : 1; }
        i += own ? 1 : 2;
    }
    if (!rules || i >= c) return NULL;
    size_t len = strlen(rules), text = len + 8 * PATH_MAX, list = (c + 2) * sizeof(char *);
    char *m = mmap(NULL, list + text, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANON, -1, 0);
    if (m == MAP_FAILED) return NULL;
    char *to = m + list, dir[PATH_MAX];
    memcpy(to, rules, len);
    size_t at = len;
    const char *prog = a[i], *copy = prog[0] == '/' ? arm_program(prog, x->out) : prog;
    bool ok = true;
    if (copy != prog) {   /* and what prepare-program.sh put around it: .../arm-programs/KEY */
        const char *k = strstr(copy, "/arm-programs/"), *e = k ? strchr(k + 14, '/') : NULL;
        ok = arm_rule(to, text, &at, "file-read* process-exec", "literal", copy) &&
             (!e || snprintf(dir, sizeof dir, "%.*s", (int)(e - copy), copy) >= (int)sizeof dir || arm_rule(to, text, &at, "file-read*", "subpath", dir));
    }
    /* this library's own translator, and the one of the program: beside it, or in the app it belongs to */
    Dl_info di;
    const char *slash = dladdr((const void *)(uintptr_t)&converter_dir, &di) && di.dli_fname ? strrchr(di.dli_fname, '/') : NULL;
    if (ok && slash && snprintf(dir, sizeof dir, "%.*s", (int)(slash - di.dli_fname), di.dli_fname) < (int)sizeof dir)
        ok = arm_runtime_rules(to, text, &at, dir);
    size_t first = at;
    char up[PATH_MAX];
    if (ok && copy[0] == '/' && hao_realpath(copy, up)) {
        for (char *e; ok && first == at && (e = strrchr(up, '/')) && e != up; ) {
            *e = 0;
            static const char *const in[] = {"HaoRuntime", "MacOS/HaoRuntime"};
            for (int k = 0; ok && k < 2 && first == at; k++)
                if (snprintf(dir, sizeof dir, "%s/%s", up, in[k]) < (int)sizeof dir) ok = arm_runtime_rules(to, text, &at, dir);
        }
    }
    if (!ok || at == len) { munmap(m, list + text); return NULL; }
    char **v = (char **)(void *)m;
    size_t k = 0;
    for (size_t j = 0; j < c; j++) {
        if (j == rules_at) { v[k++] = (char *)(uintptr_t)"-p"; v[k++] = to; j += two; }
        else v[k++] = j == i ? (char *)(uintptr_t)copy : a[j];
    }
    x->rules_map = m;
    x->rules_len = list + text;
    *av = v;
    return copy != prog ? prog : NULL;
}

/* *EV with ENTRY, instead of any other that begins with NAME */
static void arm_env(arm_exec *x, char *const **ev, char *entry, const char *name)
{
    size_t c = 0, k = 0, len = strlen(name);
    while (*ev && (*ev)[c]) c++;
    x->env_len = (c + 2) * sizeof(char *);
    char **v = mmap(NULL, x->env_len, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANON, -1, 0);
    if (v == MAP_FAILED) return;
    v[k++] = entry;
    for (size_t j = 0; j < c; j++) if (strncmp((*ev)[j], name, len)) v[k++] = (*ev)[j];
    x->env_map = v;
    *ev = v;
}

/* PATH as the kernel would name it to the program: absolute, links kept */
static bool arm_place(arm_exec *x, const char *path)
{
    size_t n = sizeof ARM_PLACE - 1;
    memcpy(x->place, ARM_PLACE, n + 1);
    if (path[0] != '/') {
        if (!getcwd(x->place + n, PATH_MAX)) return false;
        n += strlen(x->place + n);
        while (path[0] == '.' && path[1] == '/') path += 2;
        x->place[n++] = '/';
    }
    return strlcpy(x->place + n, path, sizeof x->place - n) < sizeof x->place - n;
}

/* What to execute instead of PATH, with changed *AV and *EV where needed. arm_exec_done releases X afterwards. */
static const char *arm_exec_prepare(arm_exec *x, const char *path, char *const **av, char *const **ev)
{
    int saved = errno;
    bool shell = false, place = false;
    x->argv_map = x->env_map = x->rules_map = NULL;
    if (path && *av && !strcmp(path, "/usr/bin/sandbox-exec")) {
        const char *prog = arm_sandbox(x, av);
        if (prog && arm_place(x, prog)) arm_env(x, ev, x->place, ARM_PLACE);
        errno = saved;
        return path;
    }
    const char *r = arm_program(path, x->out);
    if (r != path) place = arm_place(x, path);
    else r = arm_shell(path, x, &shell);
    int fd = r == path && path && *av && access(path, X_OK) == 0 ? open(path, O_RDONLY | O_CLOEXEC | O_NONBLOCK) : -1;
    if (fd >= 0) {
        /* as the kernel runs a "#!" script: the interpreter, its one argument, the script, the arguments */
        struct stat st;
        ssize_t n = fstat(fd, &st) == 0 && S_ISREG(st.st_mode) ? pread(fd, x->line, sizeof x->line - 1, 0) : -1;
        close(fd);
        char *nl = n > 2 && x->line[0] == '#' && x->line[1] == '!' ? memchr(x->line, '\n', (size_t)n) : NULL;
        if (nl) {
            *nl = 0;
            char *ip = x->line + 2 + strspn(x->line + 2, " \t"), *arg = ip + strcspn(ip, " \t");
            if (*arg) { *arg++ = 0; arg += strspn(arg, " \t"); }
            for (char *e = arg + strlen(arg); e > arg && (e[-1] == ' ' || e[-1] == '\t' || e[-1] == '\r'); ) *--e = 0;
            const char *sub = *ip == '/' ? arm_program(ip, x->out) : ip;
            if (sub != ip) place = arm_place(x, ip);
            else sub = arm_shell(ip, x, &shell);
            if (sub != ip) {
                size_t c = 0;
                while ((*av)[c]) c++;
                x->argv_len = (c + 5) * sizeof(char *);
                char **v = mmap(NULL, x->argv_len, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANON, -1, 0);
                if (v == MAP_FAILED) shell = place = false;
                else {
                    size_t k = 0;
                    v[k++] = ip;
                    if (*arg) v[k++] = arg;
                    v[k++] = (char *)(uintptr_t)path;
                    for (size_t j = 1; j < c; j++) v[k++] = (*av)[j];
                    x->argv_map = v;
                    *av = v;
                    r = sub;
                }
            }
        }
    }
    if (shell) arm_env(x, ev, x->insert, ARM_INSERT);
    else if (place) arm_env(x, ev, x->place, ARM_PLACE);
    errno = saved;
    return r;
}

static void arm_exec_done(arm_exec *x)
{
    int saved = errno;
    if (x->argv_map) munmap(x->argv_map, x->argv_len);
    if (x->env_map) munmap(x->env_map, x->env_len);
    if (x->rules_map) munmap(x->rules_map, x->rules_len);
    errno = saved;
}
