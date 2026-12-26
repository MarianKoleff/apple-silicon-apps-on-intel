#include <libkern/OSCacheControl.h>
#include <stdint.h>
#include <stdio.h>
#include <sys/mman.h>
#include <sys/time.h>
static double now(void){struct timeval t;gettimeofday(&t,0);return t.tv_sec+t.tv_usec/1e6;}
/* a JIT's life: many functions made, used and replaced. Time for a fixed piece of work must stay the same. */
int main(void){ enum{F=2000,N=60}; uint32_t*m=mmap(0,4<<20,7,MAP_PRIVATE|MAP_ANON|MAP_JIT,-1,0); int bad=0; for(int round=0;round<400;round++){ double t=now(); for(int f=0;f<F;f++){ uint32_t*c=m+f*64; for(int k=0;k<N;k++) c[k]=0x91000000|((uint32_t)((round+k)&1023)<<10); c[N]=0xd65f03c0; } sys_icache_invalidate(m,F*256); long want=0; for(int k=0;k<N;k++) want+=(round+k)&1023; for(int u=0;u<20;u++) for(int f=0;f<F;f++) if(((long(*)(long))(m+f*64))(0)!=want) bad++; if(round%50==0||round==399) printf("round %d %.0f ms bad %d\n",round,(now()-t)*1e3,bad),fflush(stdout);} return bad!=0; }
