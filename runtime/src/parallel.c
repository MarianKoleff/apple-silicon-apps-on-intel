/* LOCAL ADDITION: long loops of an image's load (page hashes, the search for function addresses) on several processors. Every
 * process of an app that is one large library went through them alone, before its first instruction. The threads end before
 * hao_parallel returns; they run code of this file's callers only, never guest code. */
#include <pthread.h>
#include <stdatomic.h>
#include <unistd.h>
#include "hao/parallel.h"

#define PARTS_MAX 4
typedef struct { void (*part)(void *ctx, uint64_t lo, uint64_t hi); void *ctx; uint64_t n, step; _Atomic uint64_t next; } job;

static void *work(void *arg)
{
    job *j = arg;
    for (;;) {
        uint64_t lo = atomic_fetch_add_explicit(&j->next, j->step, memory_order_relaxed);
        if (lo >= j->n) return NULL;
        j->part(j->ctx, lo, j->n - lo < j->step ? j->n : lo + j->step);
    }
}
void hao_parallel(uint64_t n, uint64_t step, void (*part)(void *ctx, uint64_t lo, uint64_t hi), void *ctx)
{
    job j = {part, ctx, n, step, 0};
    pthread_t th[PARTS_MAX - 1];
    long cpus = n > 4 * step ? sysconf(_SC_NPROCESSORS_ONLN) / 2 : 1;
    int more = cpus > PARTS_MAX ? PARTS_MAX - 1 : (int)cpus - 1, k = 0;
    while (k < more && !pthread_create(&th[k], NULL, work, &j)) k++;
    (void)work(&j);
    while (k > 0) pthread_join(th[--k], NULL);
}
