#import <Foundation/Foundation.h>
#include <malloc/malloc.h>
#include <os/lock.h>
#include <pthread.h>
/* an allocator of the app's own that becomes the default zone, with a lock that must not be taken twice */
static os_unfair_lock L=OS_UNFAIR_LOCK_INIT; static malloc_zone_t *sys, Z; static char heap[64<<20] __attribute__((aligned(16384))); static size_t top; static long calls;
static size_t zsize(malloc_zone_t*z,const void*p){ return (char*)p>=heap&&(char*)p<heap+sizeof heap? ((size_t*)p)[-2]:0; }
static void *zm(malloc_zone_t*z,size_t n){ os_unfair_lock_lock(&L); calls++; size_t a=(n+15&~15ul)+16; void*r=0; if(top+a<=sizeof heap){ r=heap+top+16; ((size_t*)r)[-2]=n?n:1; top+=a; } os_unfair_lock_unlock(&L); return r?r:sys->malloc(sys,n); }
static void *zc(malloc_zone_t*z,size_t a,size_t b){ void*p=zm(z,a*b); if(p) memset(p,0,a*b); return p; }
static void *zv(malloc_zone_t*z,size_t n){ return sys->valloc(sys,n); }
static void zf(malloc_zone_t*z,void*p){ if(!p) return; os_unfair_lock_lock(&L); calls++; bool own=(char*)p>=heap&&(char*)p<heap+sizeof heap; os_unfair_lock_unlock(&L); if(!own){ malloc_zone_t*o=sys; o->free(o,p);} }
static void *zr(malloc_zone_t*z,void*p,size_t n){ if(!p) return zm(z,n); size_t o=zsize(z,p); if(!o) return sys->realloc(sys,p,n); void*q=zm(z,n); memcpy(q,p,o<n?o:n); return q; }
static void zd(malloc_zone_t*z){} static void *zma(malloc_zone_t*z,size_t a,size_t n){ return sys->memalign(sys,a,n); } static void zfd(malloc_zone_t*z,void*p,size_t n){ zf(z,p); }
static kern_return_t en(task_t t,void*c,unsigned m,vm_address_t z,memory_reader_t r,vm_range_recorder_t rr){return 0;} static size_t gs(malloc_zone_t*z,size_t n){return n;} static boolean_t ck(malloc_zone_t*z){return 1;} static void pr(malloc_zone_t*z,boolean_t v){} static void lg(malloc_zone_t*z,void*a){} static void fl(malloc_zone_t*z){os_unfair_lock_lock(&L);} static void fu(malloc_zone_t*z){L=(os_unfair_lock)OS_UNFAIR_LOCK_INIT;} static void st(malloc_zone_t*z,malloc_statistics_t*s){memset(s,0,sizeof*s);} static boolean_t lo(malloc_zone_t*z){return 0;}
static struct malloc_introspection_t I={en,gs,ck,pr,lg,fl,fu,st,lo};
static pthread_key_t key; static void td(void*p){ os_unfair_lock_lock(&L); calls++; os_unfair_lock_unlock(&L); }
static void *th(void*a){ pthread_setspecific(key,&key); @autoreleasepool{ for(int i=0;i<200;i++){ NSArray*d=[[NSFileManager defaultManager] contentsOfDirectoryAtPath:@"/usr/lib/../lib" error:nil]; if(!d.count) return (void*)1; NSString*s=[NSString stringWithFormat:@"%d-%@",i,d[0]]; if(![s hasPrefix:[@(i) stringValue]]) return (void*)2; } } return 0; }
int main(void){ sys=malloc_default_zone(); vm_address_t*zs;unsigned n; malloc_get_all_zones(mach_task_self(),0,&zs,&n); sys=(malloc_zone_t*)zs[0];
 Z.size=zsize;Z.malloc=zm;Z.calloc=zc;Z.valloc=zv;Z.free=zf;Z.realloc=zr;Z.destroy=zd;Z.zone_name="test";Z.introspect=&I;Z.version=6;Z.memalign=zma;Z.free_definite_size=zfd;
 malloc_zone_register(&Z); malloc_zone_unregister(sys); malloc_zone_register(sys);
 pthread_key_create(&key,td); pthread_t t[4]; for(int i=0;i<4;i++) pthread_create(&t[i],0,th,0); long bad=0; for(int i=0;i<4;i++){ void*r; pthread_join(t[i],&r); bad+=(long)r; }
 char *e=strdup("x"); printf("own allocator is default: %d, calls %ld, errors %ld\n",zsize(&Z,e)!=0,calls,bad); return bad||!zsize(&Z,e); }
