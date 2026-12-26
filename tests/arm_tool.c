#include <stdio.h>
#include <libgen.h>
#include <mach-o/dyld.h>
#include <stdlib.h>
#include <string.h>
int main(int c,char**v,char**e,char**a){ char p[4096],q[4200],l[64]="?"; uint32_t n=4096; _NSGetExecutablePath(p,&n);
 if(!strcmp(v[c-1],"where")) { printf("started as %s, %s%s\n",p,a[0],getenv("HAO_PROGRAM")?" LEFT OVER":""); fflush(stdout); }
 snprintf(q,sizeof q,"%s/../share/d.txt",dirname(p)); FILE*f=fopen(q,"r"); if(f) fgets(l,64,f); l[7]=0; printf("arm tool: argc %d last %s sibling %s\n",c,v[c-1],l); return 5; }
