#include <dlfcn.h>
#include <stdio.h>
#include <string.h>
#include <fcntl.h>
#include <errno.h>
int sandbox_init_with_parameters(const char*,unsigned long long,const char*const[],char**);
int main(int c,char**v){ char*e=0; if(c>1){ const char*pr="(version 1)(allow default)(deny file-read* (subpath (param \"L\")))"; const char*ps[]={"L",v[2],0}; int r=sandbox_init_with_parameters(pr,0,ps,&e); printf("sandbox %d %s; library folder: %s\n",r,e?e:"",open(v[2],O_RDONLY)<0?"closed":"open"); fflush(stdout);} void*h=dlopen(v[c>1?1:0][0]?"./lib.dylib":"",2); if(!h){puts(dlerror());return 1;} return ((int(*)())dlsym(h,"work"))(); }
