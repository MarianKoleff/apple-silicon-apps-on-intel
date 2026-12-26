/*
 * LOCAL ADDITION: every rename in this process, also those Apple's own code makes for the app (FileManager's
 * replaceItemAt ends in renamex_np), is shown to the runtime first (app_update.c). It answers the ones that would put a new
 * version in the place of the converted app; all others happen as they are. __interpose tuples apply process-wide.
 */
#include <errno.h>
#include <fcntl.h>
#include <stdatomic.h>
#include <stdio.h>
#include "hao/app_move.h"

static _Atomic(hao_app_move_fn) guard;
void hao_identity_set_app_move(hao_app_move_fn f) { atomic_store(&guard, f); }

static bool answered(int from_folder, const char *from, int to_folder, const char *to, unsigned flags, int *answer)
{
    hao_app_move_fn f = atomic_load_explicit(&guard, memory_order_acquire);
    return f && f(from_folder, from, to_folder, to, flags, answer);
}
static int app_rename(const char *from, const char *to)
{
    int r;
    return answered(AT_FDCWD, from, AT_FDCWD, to, 0, &r) ? r : rename(from, to);
}
static int app_renamex_np(const char *from, const char *to, unsigned flags)
{
    int r;
    return answered(AT_FDCWD, from, AT_FDCWD, to, flags, &r) ? r : renamex_np(from, to, flags);
}
static int app_renameat(int ffd, const char *from, int tfd, const char *to)
{
    int r;
    return answered(ffd, from, tfd, to, 0, &r) ? r : renameat(ffd, from, tfd, to);
}
static int app_renameatx_np(int ffd, const char *from, int tfd, const char *to, unsigned flags)
{
    int r;
    return answered(ffd, from, tfd, to, flags, &r) ? r : renameatx_np(ffd, from, tfd, to, flags);
}
__attribute__((used, section("__DATA,__interpose")))
static const struct { const void *replacement, *original; } interposers[] = {
    {(const void *)app_rename, (const void *)rename}, {(const void *)app_renamex_np, (const void *)renamex_np},
    {(const void *)app_renameat, (const void *)renameat}, {(const void *)app_renameatx_np, (const void *)renameatx_np},
};
const void *hao_app_move_original(const void *fn)
{
    for (size_t k = 0; k < sizeof interposers / sizeof *interposers; k++)
        if (interposers[k].replacement == fn) return interposers[k].original;
    return NULL;
}
