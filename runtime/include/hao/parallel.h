#ifndef HAO_PARALLEL_H
#define HAO_PARALLEL_H
#include <stdint.h>
/* LOCAL: part(ctx, lo, hi) for all of 0..n in pieces of step, on up to four threads; returns when all are done (parallel.c) */
void hao_parallel(uint64_t n, uint64_t step, void (*part)(void *ctx, uint64_t lo, uint64_t hi), void *ctx);
#endif
