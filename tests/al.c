#include <stdio.h>
#include <stdint.h>
#include <sys/mman.h>
__attribute__((aligned(16384))) static char page[16384]={1}; extern const char _mh_execute_header;
int main(void){ int a=((uintptr_t)page&0x3fff)==0, r=mprotect(page,16384,PROT_READ); printf("%s %d %#lx\n",a?"aligned":"MISALIGNED",r,(uintptr_t)&_mh_execute_header&0x3fff); return !a||r; }
