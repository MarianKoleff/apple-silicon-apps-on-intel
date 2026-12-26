#include <libkern/OSCacheControl.h>
#include <pthread.h>
#include <stdatomic.h>
#include <stdint.h>
#include <stdio.h>
#include <sys/mman.h>
/* one thread publishes new versions; readers must never see a version older than one already announced */
static uint32_t *m; static atomic_long ver; static atomic_int stop; static atomic_long bad, runs;
static void *rd(void *a){ long (*f)(long)=(void*)m; while(!stop){ long v=ver; long r=f(0); if(r<v) bad++; runs++; } return 0; }
int main(void){ m=mmap(0,0x4000,7,MAP_PRIVATE|MAP_ANON|MAP_JIT,-1,0); m[0]=0x91000000; m[1]=0xd65f03c0; sys_icache_invalidate(m,8);
 pthread_t t[6]; for(int i=0;i<6;i++) pthread_create(&t[i],0,rd,0);
 for(long i=1;i<4096;i++){ m[0]=0x91000000|((uint32_t)i<<10); sys_icache_invalidate(m,4); ver=i; for(volatile int k=0;k<20000;k++); }
 stop=1; for(int i=0;i<6;i++) pthread_join(t[i],0); printf("race: %ld runs, %ld stale\n",(long)runs,(long)bad); return bad!=0; }
