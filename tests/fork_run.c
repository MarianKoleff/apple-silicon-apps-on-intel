#include <malloc/malloc.h>
#include <stdio.h>
#include <string.h>
#include <sys/wait.h>
#include <unistd.h>
static volatile int locks, unlocks; static malloc_introspection_t in; static malloc_zone_t z;
static void fl(malloc_zone_t*q){ locks++; } static void fu(malloc_zone_t*q){ unlocks++; }
static size_t sz(malloc_zone_t*q,const void*p){ return 0; }
int main(void){ malloc_zone_t*d=malloc_default_zone(); z=*d; in=*d->introspect; in.force_lock=fl; in.force_unlock=fu; in.reinit_lock=fu; z.size=sz; z.introspect=&in; z.zone_name="t"; malloc_zone_register(&z);
 for(int i=0;i<3;i++){ pid_t p=fork(); if(!p) _exit(unlocks>0?7:8); int st; waitpid(p,&st,0); printf("fork %d: child %s %d\n",i,WIFEXITED(st)?"exit":"SIGNAL",WIFEXITED(st)?WEXITSTATUS(st):WTERMSIG(st)); }
 printf("locks=%d\n",locks); return 0; }
