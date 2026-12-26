#ifndef HAO_SYSIMAGE_H
#define HAO_SYSIMAGE_H
#include <stdbool.h>
#include <stdint.h>
#include <mach-o/loader.h>
#include <dlfcn.h>
/* LOCAL: the image of the dyld shared cache an address lies in, remembered (sysimage.c). text: its __TEXT, and whether that is executable */
typedef struct { const struct mach_header *header; const char *path; uint64_t text_lo, text_hi; bool exec; } hao_sysimage;
/* false: not in the shared cache, or not found: ask dyld */
bool hao_sysimage_at(uint64_t a, hao_sysimage *out);
/* dyld_image_header_containing_address and dyld_image_path_containing_address, through it */
const struct mach_header *hao_image_header_at(const void *a);
const char *hao_image_path_at(const void *a);
/* A handle for the library that has NAME (with its underscore) among those PATH re-exports, to be given to dlsym; NULL: PATH has it itself,
 * or it is not known: dlsym with PATH's own handle, as ever */
void *hao_reexport_handle(const char *path, const char *name);
/* dladdr, the same answer */
int hao_sys_dladdr(const void *a, Dl_info *info);
#define dladdr hao_sys_dladdr
void hao_sysimage_fork_child(void);
#endif
