#include <libkern/OSCacheControl.h>
#include <pthread.h>
#include <signal.h>
#include <stdatomic.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <sys/mman.h>
#include <unistd.h>
static atomic_long bad,calls,sigs; static atomic_int stop; static uint32_t *M; enum{T=10,F=600};
/* cmp(a,b): b helper (returns difference, sometimes sleeps); a frame stays inside generated code */
static long help(const int*a,const int*b){ calls++; if((calls&0xffff)==7) usleep(3000); return (long)*a-*b; }
static uint32_t *put_call(uint32_t*c,void*fn,int add){ uint32_t*s=c; *c++=0xa9bf7bfd; uint64_t f=(uint64_t)fn; *c++=0xd2800000|(uint32_t)(f&0xffff)<<5|9; *c++=0xf2a00000|(uint32_t)(f>>16&0xffff)<<5|9; *c++=0xf2c00000|(uint32_t)(f>>32&0xffff)<<5|9; *c++=0xd63f0120; for(int i=0;i<add;i++) *c++=0x91000400; for(int i=0;i<add;i++) *c++=0xd1000400; *c++=0xa8c17bfd; *c++=0xd65f03c0; return s; }
static void h(int s){ sigs++; }
static void *w(void*p){ long id=(long)p; uint32_t*m=M+id*(F*64); unsigned r=(unsigned)id+1;
 for(int round=0;!stop;round++){ for(int f=0;f<F;f++) put_call(m+f*64,(void*)help,1+(round+f)%20); sys_icache_invalidate(m,F*256);
  for(int f=0;f<F;f+=7){ int v[40]; long sum=0,s2=0; for(int i=0;i<40;i++){ r=r*1103515245+12345; v[i]=(int)(r>>8&0xffff); sum+=v[i]; } qsort(v,40,4,(int(*)(const void*,const void*))(m+f*64)); for(int i=0;i<40;i++){ s2+=v[i]; if(i&&v[i-1]>v[i]) bad++; } if(sum!=s2) bad++; } 
  int a=9,b=4; for(int f=0;f<F;f++) if(((long(*)(int*,int*))(m+f*64))(&a,&b)!=5) bad++; } return 0; }
int main(int c,char**v){ int secs=c>1?atoi(v[1]):15; signal(SIGUSR1,h); M=mmap(0,T*F*256,7,MAP_PRIVATE|MAP_ANON|MAP_JIT,-1,0); pthread_t t[T]; for(long i=0;i<T;i++) pthread_create(&t[i],0,w,(void*)i); for(int k=0;k<secs*200;k++){ usleep(5000); pthread_kill(t[k%T],SIGUSR1); } stop=1; for(int i=0;i<T;i++) pthread_join(t[i],0); printf("calls %ld signals %ld bad %ld\n",(long)calls,(long)sigs,(long)bad); return bad!=0; }
