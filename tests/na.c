#include <dlfcn.h>
#include <stdio.h>
#include <string.h>
#include <mach-o/dyld.h>
#include <mach-o/nlist.h>
#include <mach-o/loader.h>
#include <stdlib.h>
/* find a local symbol of libhao by its symbol table */
static void *local(const char*lib,const char*sym){ for(uint32_t i=0;i<_dyld_image_count();i++){ if(!strstr(_dyld_get_image_name(i),lib)) continue; const struct mach_header_64*h=(void*)_dyld_get_image_header(i); intptr_t sl=_dyld_get_image_vmaddr_slide(i); const struct load_command*lc=(void*)(h+1); const struct symtab_command*st=0; uint64_t le=0; for(uint32_t k=0;k<h->ncmds;k++){ if(lc->cmd==LC_SYMTAB) st=(void*)lc; if(lc->cmd==LC_SEGMENT_64&&!strcmp(((struct segment_command_64*)lc)->segname,"__LINKEDIT")) le=((struct segment_command_64*)lc)->vmaddr-((struct segment_command_64*)lc)->fileoff+sl; lc=(void*)((char*)lc+lc->cmdsize);} const struct nlist_64*n=(void*)(le+st->symoff); const char*s=(char*)(le+st->stroff); for(uint32_t k=0;k<st->nsyms;k++) if(n[k].n_value&&!strcmp(s+n[k].n_un.n_strx,sym)) return (void*)(n[k].n_value+sl);} return 0; }
int main(int c,char**v){ if(!dlopen(v[1],RTLD_NOW)){puts(dlerror());return 2;} dlopen("/System/Library/Frameworks/AppKit.framework/AppKit",RTLD_NOW); dlopen("/System/Library/Frameworks/SwiftUI.framework/SwiftUI",RTLD_NOW);
 void*(*na)(const char*)=local("libhao.dylib","_hao_native_address"); if(!na){puts("no fn");return 2;} FILE*f=fopen("names.txt","r"); char l[512]; int same=0,ask=0,absent=0,diff=0; while(fgets(l,512,f)){ l[strcspn(l,"\n")]=0; void*a=na(l),*d=dlsym(RTLD_DEFAULT,l); if(!d&&!a) absent++; else if(!a) {ask++; } else if(a==d) same++; else {diff++; printf("DIFF %s %p %p\n",l,a,d);} } printf("same %d, left to dlsym %d, absent %d, different %d\n",same,ask,absent,diff); return diff!=0; }
