/* generated ARM64 code, write-once then locked, as Wasmtime does it */
#include <libkern/OSCacheControl.h>
#include <pthread.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <mach/mach.h>
__attribute__((noinline)) long selfadd(long x){ __asm__ volatile(""); return x+42; }
#define P 0x4000
static int fails; static void ck(const char *n, long g, long w){ int ok=g==w; if(!ok) fails++; printf("%-34s %s (%ld)\n",n,ok?"ok":"WRONG",g); fflush(stdout); }
static void *emit(const uint32_t *c, size_t n, void *at){
  void *p = at ? at : mmap(0,P,PROT_READ|PROT_WRITE,MAP_PRIVATE|MAP_ANON,-1,0);
  memcpy(p,c,n*4); if(mprotect(p,P,PROT_READ|PROT_EXEC)) perror("mprotect"); sys_icache_invalidate(p,P); return p; }
static long cb(long x){ return x*10; }
static int cmp_calls; 
static void *th(void *f){ long s=0; for(int i=0;i<200000;i++) s+=((long(*)(long))f)(i); return (void*)s; }
int main(void){
  uint32_t add1[]={0x91000400,0xd65f03c0};                /* add x0,x0,#1; ret */
  uint32_t add5[]={0x91001400,0xd65f03c0};                /* add x0,x0,#5; ret */
  long (*f)(long)=(long(*)(long))emit(add1,2,0); ck("simple call",f(41),42);
  long s=0; for(long i=0;i<3000000;i++) s=f(s); ck("3 million calls",s,3000000);
  /* loop: x1=0; do { x1+=x0; x0-=1 } while(x0) ; x0=x1 */
  uint32_t loop[]={0xd2800001,0x8b000021,0xd1000400,0xb5ffffc0,0xaa0103e0,0xd65f03c0};
  long (*l)(long)=(long(*)(long))emit(loop,6,0); ck("loop inside generated code",l(1000000),500000500000L);
  /* stp x29,x30,[sp,#-16]!; blr x1; add x0,x0,#1; ldp x29,x30,[sp],#16; ret */
  uint32_t call[]={0xa9bf7bfd,0xd63f0020,0x91000400,0xa8c17bfd,0xd65f03c0};
  long (*c)(long,long(*)(long))=(void*)emit(call,5,0); ck("calls back into the app",c(7,cb),71); ck("calls a system function",c(-9,(long(*)(long))labs),10);
  ck("generated calls generated",c(1,f),3);
  /* rewrite the same place: unlock, change, lock */
  mprotect((void*)f,P,PROT_READ|PROT_WRITE); emit(add5,2,(void*)f); ck("rewritten in place",f(1),6);
  /* free, then new code at the same address */
  void *a=(void*)f; munmap(a,P); void *b=mmap(a,P,PROT_READ|PROT_WRITE,MAP_PRIVATE|MAP_ANON|MAP_FIXED,-1,0);
  if(b==a){ emit(add1,2,b); ck("new code at a freed address",f(1),2); }
  pthread_t t[4]; long tot=0; for(int i=0;i<4;i++) pthread_create(&t[i],0,th,(void*)f); for(int i=0;i<4;i++){ void*r; pthread_join(t[i],&r); tot+=(long)r; } ck("four threads",tot,4*(19999900000L+200000));
  for(int i=0;i<600;i++){ uint32_t k[]={0x91000000|((uint32_t)i<<10),0xd65f03c0}; long(*g)(long)=(void*)emit(k,2,0); if(g(1)!=1+i){ ck("600 separate blocks",g(1),1+i); break;} if(i%2) munmap((void*)g,P); if(i==599) ck("600 separate blocks",1,1); }
  uint32_t q[]={0x91000400,0xd65f03c0}; void *big=mmap(0,64*P,PROT_READ|PROT_WRITE,MAP_PRIVATE|MAP_ANON,-1,0); memcpy((char*)big+63*P,q,8); mprotect((char*)big+P,63*P,PROT_READ|PROT_EXEC); ck("part of a larger mapping",((long(*)(long))((char*)big+63*P))(1),2);
  { int (*volatile cf)(const void*,const void*); /* native code calling generated code: sub w0,[x0],[x1] */ uint32_t cm[]={0xb9400000,0xb9400021,0x4b010000,0xd65f03c0}; cf=(void*)emit(cm,4,0); int v[]={5,3,9,1}; qsort(v,4,4,cf); ck("system function calls generated",v[0]*1000+v[1]*100+v[2]*10+v[3],1359); }

  { /* MAP_JIT, as V8 and Wasmtime do; patched while in use, not page aligned */
    uint32_t *m=mmap(0,64*P,PROT_READ|PROT_WRITE|PROT_EXEC,MAP_PRIVATE|MAP_ANON|MAP_JIT,-1,0); ck("MAP_JIT mapping",m!=MAP_FAILED,1);
    if(m!=MAP_FAILED){ long(*g)(long)=(void*)(m+3); int bad=0; for(int i=0;i<3000;i++){ pthread_jit_write_protect_np(0); m[3]=0x91000000|((uint32_t)(i&4095)<<10); m[4]=0xd65f03c0; pthread_jit_write_protect_np(1); sys_icache_invalidate(m+3,8); for(int k=0;k<20;k++) if(g(1)!=1+i) bad++; } ck("patched 3000 times",bad,0);
      /* caller C loops 'bl T': T is replaced alone; C must see it. C: stp; mov x19..; simple: bl T; bl T; ret via saved lr */
      uint32_t *C=m+0x100,*T=m+0x4000; C[0]=0xa9bf7bfd; C[1]=0x94000000|(uint32_t)((T-(C+1))&0x3ffffff); C[2]=0x94000000|(uint32_t)((T-(C+2))&0x3ffffff); C[3]=0xa8c17bfd; C[4]=0xd65f03c0;
      T[1]=0xd65f03c0; sys_icache_invalidate(C,20); long(*cc)(long)=(void*)C; bad=0; for(int i=1;i<2000;i++){ T[0]=0x91000000|((uint32_t)i<<10); sys_icache_invalidate(T,4); for(int k=0;k<10;k++) if(cc(0)!=2*i) bad++; } ck("callee replaced under a caller",bad,0);
      /* flags cross a branch into replaced code: cmp x0,#5; b T2 ; T2: cset x0,eq | cset x0,ne */
      uint32_t *D=m+0x200,*E=m+0x5000; D[0]=0xf100141f; D[1]=0x14000000|(uint32_t)((E-(D+1))&0x3ffffff); E[0]=0xd2800000; E[1]=0xd65f03c0; sys_icache_invalidate(m,64*P); long(*d)(long)=(void*)D; ck("flags unused",d(5),0); for(int k=0;k<100;k++) d(5); E[0]=0x9a9f17e0; sys_icache_invalidate(E,4); ck("flags now used (eq)",d(5),1); ck("flags now used (ne)",d(6),0);
      /* middle of a hot block patched */
      uint32_t *H=m+0x300; for(int k=0;k<40;k++) H[k]=0x91000400; H[40]=0xd65f03c0; sys_icache_invalidate(H,164); long(*h)(long)=(void*)H; long z=0; for(int k=0;k<1000;k++) z=h(0); ck("40 instructions",z,40); H[30]=0x91000c00; sys_icache_invalidate(H+30,4); ck("middle patched",h(0),42);
      /* one thread patches, others run (each version returns itself; only 1 or 2 is right) */
    } }
  { uint32_t *m=mmap(0,P,PROT_READ|PROT_WRITE,MAP_PRIVATE|MAP_ANON,-1,0); int bad=0; for(int i=0;i<500;i++){ mprotect(m,P,PROT_READ|PROT_WRITE); m[0]=0x91000000|((uint32_t)i<<10); m[1]=0xd65f03c0; mprotect(m,P,PROT_READ|PROT_EXEC); if(((long(*)(long))m)(1)!=1+i) bad++; } ck("W^X toggled 500 times",bad,0); }
  { int bad=0; for(int i=0;i<2000;i++){ uint32_t*m=mmap(0,P,PROT_READ|PROT_WRITE|PROT_EXEC,MAP_PRIVATE|MAP_ANON|MAP_JIT,-1,0); m[0]=0x91000000|((uint32_t)i<<10); m[1]=0xd65f03c0; if(((long(*)(long))m)(1)!=1+i) bad++; munmap(m,P);} ck("2000 map/run/unmap, same address",bad,0); }
  { /* a function of this program seen at another address, as V8 does with its built-ins */
    vm_address_t at=0; vm_prot_t c1,m1; uintptr_t f=(uintptr_t)selfadd, pg=f&~(uintptr_t)(P-1); kern_return_t kr=vm_remap(mach_task_self(),&at,P,0,VM_FLAGS_ANYWHERE,mach_task_self(),pg,0,&c1,&m1,VM_INHERIT_NONE); ck("remap own code",kr,0); if(!kr) ck("runs at the new address",((long(*)(long))(at+(f-pg)))(4),46); }
  printf(fails?"FAILED %d\n":"ALL OK\n",fails); return fails; }
