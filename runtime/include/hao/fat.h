/*
 * LOCAL ADDITION: hao/fat.h, the table of a converted app's main program.
 * It lists the Intel part only; the ARM part's entry follows after an empty one (converter/seal.py). macOS names an
 * app by all the parts a program file lists, and gives up when they were signed by different people (the maker's ARM
 * part, our ad hoc Intel part): it then refuses every permission without asking. Apple's own readers look at the one
 * entry right behind the table for a hidden ARM part, hence the empty one. The Intel part's signature covers which
 * ARM part belongs to it (__hao_slice), so nothing here is trusted.
 */
#ifndef HAO_FAT_H
#define HAO_FAT_H

#include <mach-o/fat.h>
#include <mach/machine.h>
#include <stdint.h>
#include <string.h>

#define HAO_FAT_HIDDEN_LEN (sizeof(struct fat_header) + 3 * sizeof(struct fat_arch))

/* The entries to read of the file whose first N bytes are at H: the count it states, or 3 for the table above. */
static inline uint32_t hao_fat_count(const void *h, uint64_t n)
{
    struct { struct fat_header f; struct fat_arch a[3]; } t;
    static const struct fat_arch none;
    if (n < sizeof t.f) return 0;
    memcpy(&t, h, n < sizeof t ? sizeof t.f : sizeof t);
    uint32_t count = __builtin_bswap32(t.f.nfat_arch);
    if (n < sizeof t || t.f.magic != FAT_CIGAM || count != 1) return count;
    return __builtin_bswap32((uint32_t)t.a[0].cputype) == CPU_TYPE_X86_64 && !memcmp(&t.a[1], &none, sizeof none) &&
           __builtin_bswap32((uint32_t)t.a[2].cputype) == CPU_TYPE_ARM64 ? 3 : 1;
}

#endif
