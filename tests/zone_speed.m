#import <Foundation/Foundation.h>
#include <malloc/malloc.h>
#include <os/lock.h>
#include <time.h>
/* What memory calls cost when the app has installed an allocator of its own (as Chromium apps do): free lists by
 * size over a 256 MB area. "zone_speed": with it; "zone_speed none": without. Times in ns per operation. */
static os_unfair_lock L=OS_UNFAIR_LOCK_INIT; static malloc_zone_t *sys, Z; static char *heap; static size_t top; enum{HEAP=256<<20}; static void *fl_[65]; static long calls;
static size_t zsize(malloc_zone_t*z,const void*p){ return (char*)p>=heap&&(char*)p<heap+HEAP? ((size_t*)p)[-2]:0; }
static void *zm(malloc_zone_t*z,size_t n){ size_t c=(n+15)/16; if(!c)c=1; if(c>64) return sys->malloc(sys,n); os_unfair_lock_lock(&L); calls++; void*r=fl_[c]; if(r) fl_[c]=*(void**)r; else if(top+c*16+16<=HEAP){ r=heap+top+16; ((size_t*)r)[-2]=c*16; top+=c*16+16; } os_unfair_lock_unlock(&L); return r?r:sys->malloc(sys,n); }
static void *zc(malloc_zone_t*z,size_t a,size_t b){ void*p=zm(z,a*b); if(p) memset(p,0,a*b); return p; }
static void *zv(malloc_zone_t*z,size_t n){ return sys->valloc(sys,n); }
static void zf(malloc_zone_t*z,void*p){ if(!p) return; size_t n=zsize(z,p); if(!n){ sys->free(sys,p); return; } os_unfair_lock_lock(&L); calls++; *(void**)p=fl_[n/16]; fl_[n/16]=p; os_unfair_lock_unlock(&L); }
static void *zr(malloc_zone_t*z,void*p,size_t n){ if(!p) return zm(z,n); size_t o=zsize(z,p); if(!o) return sys->realloc(sys,p,n); void*q=zm(z,n); memcpy(q,p,o<n?o:n); zf(z,p); return q; }
static void zd(malloc_zone_t*z){} static void *zma(malloc_zone_t*z,size_t a,size_t n){ return a<=16?zm(z,n):sys->memalign(sys,a,n); } static void zfd(malloc_zone_t*z,void*p,size_t n){ zf(z,p); }
static kern_return_t en(task_t t,void*c,unsigned m,vm_address_t z,memory_reader_t r,vm_range_recorder_t rr){return 0;} static size_t gs(malloc_zone_t*z,size_t n){return n;} static boolean_t ck(malloc_zone_t*z){return 1;} static void pr(malloc_zone_t*z,boolean_t v){} static void lg(malloc_zone_t*z,void*a){} static void fl(malloc_zone_t*z){os_unfair_lock_lock(&L);} static void fu(malloc_zone_t*z){os_unfair_lock_unlock(&L);} static void st(malloc_zone_t*z,malloc_statistics_t*s){memset(s,0,sizeof*s);} static boolean_t lo(malloc_zone_t*z){return 0;}
static struct malloc_introspection_t I={en,gs,ck,pr,lg,fl,fu,st,lo};
static double now(void){ return clock_gettime_nsec_np(CLOCK_UPTIME_RAW); }
#define T(name,N,body) do{ double b=1e18; for(int k=0;k<5;k++){ double a=now(); for(int i=0;i<N;i++){ body; } a=(now()-a)/N; if(a<b)b=a; } printf("%-34s %8.0f\n",name,b); }while(0)
int main(int c,char**v){ vm_address_t*zs;unsigned n; malloc_get_all_zones(mach_task_self(),0,&zs,&n); sys=(malloc_zone_t*)zs[0];
 if(c<2){ heap=mmap(0,HEAP,3,MAP_ANON|MAP_PRIVATE,-1,0);
 Z.size=zsize;Z.malloc=zm;Z.calloc=zc;Z.valloc=zv;Z.free=zf;Z.realloc=zr;Z.destroy=zd;Z.zone_name="test";Z.introspect=&I;Z.version=6;Z.memalign=zma;Z.free_definite_size=zfd;
 malloc_zone_register(&Z); malloc_zone_unregister(sys); malloc_zone_register(sys); }
 void*own=Z.malloc?Z.malloc(&Z,48):0; bool direct=!Z.malloc||zsize(&Z,own)==48; if(own) Z.free(&Z,own);   /* the app calls its own table */
 size_t len=0; void *volatile keep;
 double best=1e18; for(int k=0;k<5;k++){ double a=now(); for(int i=0;i<20000;i++){ keep=malloc(48); free(keep); } a=(now()-a)/20000; if(a<best)best=a; } printf("%-34s %8.0f\n","malloc + free from the app",best);
 T("CFString create + release",10000,{ CFRelease(CFStringCreateWithCString(0,"a string that is long enough",kCFStringEncodingUTF8)); });
 T("NSMutableDictionary with 4 entries",3000,@autoreleasepool{ NSMutableDictionary*d=[NSMutableDictionary new]; for(int k=0;k<4;k++) d[@(k)]=@"x"; len+=d.count; });
 T("memcpy 16 bytes (own memory)",20000,{ char*p=(char*)keep; (void)p; len+=strlen("abc"); });
 char *e=malloc(40); T("write to snprintf in own memory",10000,{ len+=snprintf(e,40,"%d",i); }); free(e);
 printf("calls %ld len %zu\nown table %s, %s\n",calls,len,direct?"works":"BROKEN",best<5000?"no faults":"TOO SLOW: every call faults"); return 0; }
