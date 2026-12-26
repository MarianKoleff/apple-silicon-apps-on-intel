/* Random programs for the copies in the graphics card's memory (runtime/src/metal_copies.m). Shared buffers are read and written by the
 * card, by this program and by macOS (read, fread, pread), before and after encoding, with several command buffers under way. What the
 * card reads is compared with a model on the processor. ./metal_copies SEED ROUNDS [LIBRARY [broken]]
 * With LIBRARY (libhao_metal.dylib) an Intel build tests it alone; "broken" repairs faults without telling it: this must find errors. */
#import <Foundation/Foundation.h>
#import <Metal/Metal.h>
#include <dlfcn.h>
#include <fcntl.h>
#include <pthread.h>
#include <signal.h>
#include <sys/mman.h>
#include <sys/uio.h>
#include <unistd.h>
static NSString *const source = @"#include <metal_stdlib>\nusing namespace metal;\n"
"static uint walk(device const uint *a, uint n, uint i) { uint s = i; for (uint k = i; k < n; k += 256) s = s * 31 + a[k]; return s; }\n"
"kernel void look(device const uint *a [[buffer(0)]], device uint *o [[buffer(1)]], constant uint &n [[buffer(2)]], uint i [[thread_position_in_grid]]) { o[i] = walk(a, n, i); }\n"
"kernel void look2(device const uint *a [[buffer(0)]], device uint *o [[buffer(1)]], constant uint2 &n [[buffer(2)]], device const uint *b [[buffer(3)]], uint i [[thread_position_in_grid]]) { o[i] = walk(a, n.x, i) ^ (walk(b, n.y, i) * 7); }\n"
"kernel void put(device uint *a [[buffer(0)]], constant uint2 &v [[buffer(2)]], uint i [[thread_position_in_grid]]) { a[i] = i * v.x + v.y; }\n"
"kernel void both(device const uint *a [[buffer(0)]], device uint *o [[buffer(1)]], constant uint &n [[buffer(2)]], device uint *b [[buffer(3)]], uint i [[thread_position_in_grid]]) { b[i] = i + 5; o[i] = a[i + 256]; }\n"
"vertex void turn(uint i [[vertex_id]], device const uint *a [[buffer(0)]], device uint *o [[buffer(1)]]) { o[i] = a[i] * 3 + i; }\n"
"struct Far { device uint *q; };\nkernel void far(constant Far &f [[buffer(0)]], constant uint &v [[buffer(2)]], uint i [[thread_position_in_grid]]) { f.q[i] = i * 3 + v; }\n";
enum { BUFS = 10, OPEN = 2, OPS = 14, OUT = 256 };
typedef struct { int kind, a, b, off, in, from; uint32_t x, y; uint32_t *got; } op;            /* in: the encoder; from: who wrote what it reads */
static const char *const encoders[] = {"serial", "concurrent", "blit", "render", "program"}; static int last[10], lastkind[10];
typedef struct { id<MTLCommandBuffer> c; op ops[OPS]; int n; uint32_t uses; bool sent; uint32_t want[OPS][OUT]; } work;
static id<MTLDevice> d; static id<MTLCommandQueue> q; static id<MTLComputePipelineState> look, look2, put, both; static id<MTLRenderPipelineState> turn; static id<MTLBuffer> index_;
static id<MTLBuffer> buf[BUFS]; static uint32_t *model[BUFS]; static uint32_t words[BUFS];
static uint64_t seed; static uint32_t rnd(uint32_t n) { seed ^= seed << 13; seed ^= seed >> 7; seed ^= seed << 17; return (uint32_t)(seed >> 20) % n; }
static int (*begin)(const void *, size_t); static void (*end)(int); static bool (*fault)(uintptr_t); static bool broken; static long bad, checked;
static void on_fault(int s, siginfo_t *i, void *c) { (void)c; if (broken) { uintptr_t p = (uintptr_t)i->si_addr & ~4095ul; if (!mprotect((void *)p, 4096, 3)) return; } else if (fault && fault((uintptr_t)i->si_addr)) return; signal(s, SIG_DFL); }
static void make(int k) { words[k] = (16384 << rnd(5)) + (rnd(3) ? 0 : 1024 * rnd(8)); size_t n = words[k] * 4ul; model[k] = realloc(model[k], n); for (uint32_t i = 0; i < words[k]; i++) model[k][i] = i * 2654435761u + k;
  buf[k] = rnd(2) ? [d newBufferWithBytes:model[k] length:n options:0] : [d newBufferWithLength:n options:MTLResourceStorageModeShared]; memcpy(buf[k].contents, model[k], n); }
static void walk(const uint32_t *a, uint32_t n, uint32_t *o) { for (uint32_t i = 0; i < OUT; i++) { uint32_t s = i; for (uint32_t k = i; k < n; k += OUT) s = s * 31 + a[k]; o[i] = s; } }
static void replay(work *w) { for (int k = 0; k < w->n; k++) { op *p = &w->ops[k]; uint32_t *m = model[p->a], *o = w->want[k], t[OUT]; p->from = last[p->a] * 10 + lastkind[p->a]; if (p->kind >= 2 && p->kind < 6) { int z = p->kind == 4 ? p->b : p->a; last[z] = p->in; lastkind[z] = p->kind; }
  switch (p->kind) { case 0: walk(m + p->off, words[p->a] - p->off, o); break; case 1: walk(m, words[p->a], o); walk(model[p->b], words[p->b], t); for (int i = 0; i < OUT; i++) o[i] ^= t[i] * 7; break;
    case 2: for (uint32_t i = 0; i < words[p->a]; i++) m[i] = i * p->x + p->y; break; case 3: for (int i = 0; i < OUT; i++) o[i] = m[i + OUT], m[i] = i + 5; break;
    case 4: { uint32_t n = MIN(words[p->a], words[p->b]); memmove(model[p->b], m, n * 4ul); break; } case 5: memset(m, p->x & 255, words[p->a] * 4ul); break;
    case 6: for (int i = 0; i < OUT; i++) o[i] = m[i * 64] * 3 + i * 64; break; case 7: { uint32_t z[64]; for (int i = 0; i < 64; i++) z[i] = p->x + i; for (int i = 0; i < OUT; i++) o[i] = i < 64 ? i * 31 + z[i] : i; break; } } } }
static void check(work *w) { [w->c waitUntilCompleted]; if (w->c.error) { printf("error: %s\n", w->c.error.localizedDescription.UTF8String); bad++; }
  for (int k = 0; k < w->n; k++) { op *p = &w->ops[k]; if (!p->got) continue; checked++; int s = p->kind == 6 ? 64 : 1; for (int i = 0; i < OUT; i++) if (p->got[i * s] != w->want[k][i]) { if (bad++ < 5) printf("wrong: kind %d (%s, op %d of %d), written by kind %d (%s), buffer %d (%u words) at %d: %#x, not %#x\n", p->kind, encoders[p->in], k, w->n, p->from % 10, encoders[p->from / 10], p->a, words[p->a], i, p->got[i * s], w->want[k][i]); break; } }
  w->c = nil; w->n = 0; w->uses = 0; w->sent = false; }
static NSMutableArray *keep;
static void encode(work *w, bool concurrent) { concurrent = concurrent && !getenv("SERIAL");   /* AMD loses their order without libhao_metal */
  id<MTLComputeCommandEncoder> x = nil; int m = 1 + rnd(4);
  while (m-- && w->n < OPS) { op *p = &w->ops[w->n++]; *p = (op){0}; uint32_t r = rnd(100); p->a = rnd(BUFS); p->b = rnd(BUFS); p->x = rnd(1 << 20); p->y = rnd(1 << 20);
    p->kind = r < 58 ? 0 : r < 80 ? 1 : r < 82 ? 2 : r < 84 ? 3 : r < 86 ? 4 : r < 87 ? 5 : r < 95 ? 6 : 7; if (p->kind == 4 && p->a == p->b) p->kind = 0; p->off = p->kind == 0 && rnd(3) == 0 ? 64 * (1 + rnd(50)) : 0;
    w->uses |= 1u << p->a | 1u << p->b; id<MTLBuffer> o = [d newBufferWithLength:p->kind == 6 ? 65536 : 1024 options:0]; [keep addObject:o]; if (p->kind < 2 || p->kind == 3 || p->kind > 5) p->got = o.contents;
    p->in = p->kind == 4 || p->kind == 5 ? 2 : p->kind == 6 ? 3 : concurrent;
    if (p->kind == 4 || p->kind == 5) { [x endEncoding]; x = nil; id<MTLBlitCommandEncoder> b = [w->c blitCommandEncoder];
      if (p->kind == 4) [b copyFromBuffer:buf[p->a] sourceOffset:0 toBuffer:buf[p->b] destinationOffset:0 size:MIN(words[p->a], words[p->b]) * 4ul]; else [b fillBuffer:buf[p->a] range:NSMakeRange(0, words[p->a] * 4ul) value:p->x & 255]; [b endEncoding]; continue; }
    if (p->kind == 6) { [x endEncoding]; x = nil; MTLRenderPassDescriptor *g = [MTLRenderPassDescriptor new]; g.renderTargetWidth = g.renderTargetHeight = 16; g.defaultRasterSampleCount = 1;
      id<MTLRenderCommandEncoder> y = [w->c renderCommandEncoderWithDescriptor:g]; [y setRenderPipelineState:turn]; [y setVertexBuffer:buf[p->a] offset:0 atIndex:0]; [y setVertexBuffer:o offset:0 atIndex:1];
      [y drawIndexedPrimitives:MTLPrimitiveTypePoint indexCount:16384 indexType:MTLIndexTypeUInt32 indexBuffer:index_ indexBufferOffset:0]; [y endEncoding]; continue; }
    if (!x) x = concurrent ? [w->c computeCommandEncoderWithDispatchType:MTLDispatchTypeConcurrent] : [w->c computeCommandEncoder]; else if (concurrent) [x memoryBarrierWithScope:MTLBarrierScopeBuffers];
    uint32_t n[2] = {words[p->a] - p->off, words[p->b]}; NSUInteger threads = OUT;
    switch (p->kind) { case 0: [x setComputePipelineState:look]; if (p->off) { [x setBuffer:buf[p->a] offset:0 atIndex:0]; [x setBufferOffset:p->off * 4 atIndex:0]; } else { const id<MTLBuffer> l[2] = {buf[p->a], o}; const NSUInteger z[2] = {0, 0}; [x setBuffers:l offsets:z withRange:NSMakeRange(0, 2)]; } break;
      case 1: [x setBuffer:buf[p->a] offset:0 atIndex:0]; [x setBuffer:buf[p->b] offset:0 atIndex:3]; [x setComputePipelineState:look2]; break;
      case 2: [x setComputePipelineState:put]; [x setBuffer:buf[p->a] offset:0 atIndex:0]; n[0] = p->x; n[1] = p->y; threads = words[p->a]; break;
      case 3: [x setComputePipelineState:both]; [x setBuffer:buf[p->a] offset:0 atIndex:0]; [x setBuffer:buf[p->a] offset:0 atIndex:3]; break;
      default: { uint32_t z[64]; for (int i = 0; i < 64; i++) z[i] = p->x + i; [x setComputePipelineState:look]; [x setBytes:z length:256 atIndex:0]; n[0] = 64; } }
    [x setBuffer:o offset:0 atIndex:1]; [x setBytes:n length:8 atIndex:2]; [x dispatchThreads:MTLSizeMake(threads, 1, 1) threadsPerThreadgroup:MTLSizeMake(32, 1, 1)]; }
  [x endEncoding]; }
typedef struct { char *p; size_t n; int v; } job; static void *other(void *a) { job *j = a; sigset_t s; sigfillset(&s); if (!begin) pthread_sigmask(SIG_SETMASK, &s, NULL); memset(j->p, j->v, j->n); return NULL; }
static void change(int k, int file, const char *data, FILE *f) { size_t all = words[k] * 4ul, at = rnd((uint32_t)all), n = rnd(3) ? 1 + rnd((uint32_t)MIN(all - at, 200000)) : 1; char *p = (char *)buf[k].contents + at, *m = (char *)model[k] + at; n = MIN(n, all - at); int from = rnd(1000), g = 0;
  switch (rnd(8)) { case 0: memset(p, from, n); memset(m, from, n); break; case 1: memcpy(p, data + from, n); memcpy(m, data + from, n); break; case 2: p[n - 1] = m[n - 1] = (char)from; break;
    case 3: if (begin) g = begin(p, n); if (pread(file, p, n, from) != (ssize_t)n) { bad++; perror("pread"); } if (g) end(g); memcpy(m, data + from, n); break;
    case 4: if (begin) g = begin(p, n); fseek(f, from, SEEK_SET); if (fread(p, 1, n, f) != n) { bad++; perror("fread"); } if (g) end(g); memcpy(m, data + from, n); break;
    case 5: if (begin) g = begin(p, n); lseek(file, from, SEEK_SET); { struct iovec v[2] = {{p, n / 2}, {p + n / 2, n - n / 2}}; if (readv(file, v, 2) != (ssize_t)n) { bad++; perror("readv"); } } if (g) end(g); memcpy(m, data + from, n); break;
    case 6: { size_t w = at / 4; if (w < words[k]) { __atomic_fetch_add((uint32_t *)buf[k].contents + w, 77, __ATOMIC_SEQ_CST); model[k][w] += 77; } break; }
    default: { job j = {p, n, from}; pthread_t t; pthread_create(&t, NULL, other, &j); pthread_join(t, NULL); memset(m, from, n); } } }
/* A buffer that has a copy is written in ways the random programs do not have; each time the card must read the new values. */
static uint32_t *sum(id<MTLBuffer> b, uint32_t n) { id<MTLBuffer> o = [d newBufferWithLength:1024 options:0]; static uint32_t got[OUT]; id<MTLCommandBuffer> c = [q commandBuffer]; id<MTLComputeCommandEncoder> x = [c computeCommandEncoder]; [x setComputePipelineState:look];
  [x setBuffer:b offset:0 atIndex:0]; [x setBuffer:o offset:0 atIndex:1]; [x setBytes:&n length:4 atIndex:2]; [x dispatchThreads:MTLSizeMake(OUT, 1, 1) threadsPerThreadgroup:MTLSizeMake(32, 1, 1)]; [x endEncoding]; [c commit]; [c waitUntilCompleted]; memcpy(got, o.contents, 1024); return got; }
static int corners(id<MTLLibrary> l) { enum { N = 262144 }; int wrong = 0; static uint32_t want[OUT]; NSError *e = nil; id<MTLFunction> f = [l newFunctionWithName:@"far"]; id<MTLComputePipelineState> far = [d newComputePipelineStateWithFunction:f error:&e];
  for (int way = 0; way < 4; way++) for (int t = 0; t < 4; t++) @autoreleasepool { id<MTLBuffer> b = [d newBufferWithLength:N * 4 options:0], a = [d newBufferWithLength:65536 options:0]; uint32_t *p = b.contents, v = 100 * way + t; for (int i = 0; i < N; i++) p[i] = i; for (int i = 0; i < 16384; i++) ((uint32_t *)a.contents)[i] = i * v;
    for (int i = 0; i < 12; i++) sum(b, N);                        /* long enough for a copy */
    id<MTLCommandBuffer> c = [q commandBuffer];
    if (way < 2) { id<MTLArgumentEncoder> g = [f newArgumentEncoderWithBufferIndex:0]; id<MTLBuffer> z = [d newBufferWithLength:g.encodedLength options:0]; [g setArgumentBuffer:z offset:0]; [g setBuffer:b offset:0 atIndex:0];     /* through another buffer; 1: and does not say that it writes */
      id<MTLComputeCommandEncoder> x = [c computeCommandEncoder]; [x setComputePipelineState:far]; [x setBuffer:z offset:0 atIndex:0]; [x setBytes:&v length:4 atIndex:2]; [x useResource:b usage:way ? MTLResourceUsageRead : MTLResourceUsageRead | MTLResourceUsageWrite]; [x dispatchThreads:MTLSizeMake(N, 1, 1) threadsPerThreadgroup:MTLSizeMake(32, 1, 1)]; [x endEncoding]; }
    if (way == 2) { MTLRenderPassDescriptor *g = [MTLRenderPassDescriptor new]; g.renderTargetWidth = g.renderTargetHeight = 16; g.defaultRasterSampleCount = 1; id<MTLParallelRenderCommandEncoder> y = [c parallelRenderCommandEncoderWithDescriptor:g];      /* several encoders for one picture */
      for (int k = 0; k < 2; k++) { id<MTLRenderCommandEncoder> x = [y renderCommandEncoder]; [x setRenderPipelineState:turn]; [x setVertexBuffer:a offset:0 atIndex:0]; [x setVertexBuffer:b offset:0 atIndex:1]; [x drawPrimitives:MTLPrimitiveTypePoint vertexStart:k * 8192 vertexCount:8192]; [x endEncoding]; } [y endEncoding]; }
    [c commit]; [c waitUntilCompleted];
    if (way == 3) for (int k = 0; k < 4; k++) { MTLTextureDescriptor *m = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:MTLPixelFormatRGBA8Unorm width:2048 height:2048 mipmapped:k == 1]; m.storageMode = k == 3 ? MTLStorageModeManaged : MTLStorageModePrivate; m.usage = MTLTextureUsageRenderTarget;
      if (k == 1) { m.textureType = MTLTextureType2DArray; m.arrayLength = 3; } if (k == 2) { m.textureType = MTLTextureType2DMultisample; m.sampleCount = 4; } if (![d newTextureWithDescriptor:m]) wrong++; }
    uint32_t *m = malloc(N * 4); for (int i = 0; i < N; i++) m[i] = way < 2 ? i * 3 + v : way == 2 && i < 16384 ? i * v * 3 + i : i; walk(m, N, want); uint32_t *got = sum(b, N); if (memcmp(p, m, N * 4)) { wrong++; printf("way %d: the buffer itself\n", way); } if (memcmp(got, want, 1024)) { wrong++; printf("way %d: old values\n", way); } free(m); }
  return wrong; }
int main(int argc, char **argv) { @autoreleasepool {
  uint64_t first = argc > 1 ? strtoull(argv[1], 0, 0) : 1; int rounds = argc > 2 ? atoi(argv[2]) : 2000; seed = first * 0x9e3779b97f4a7c15ull | 1; broken = argc > 4;
  for (id<MTLDevice> x in MTLCopyAllDevices()) if (!d && !x.hasUnifiedMemory) d = x;
  if (!d) { puts("no separate graphics card"); return 0; }
  void (*stats)(uint64_t *) = NULL;
  if (argc > 3) { void *h = dlopen(argv[3], RTLD_NOW); if (!h) { puts(dlerror()); return 1; } void (*suit)(void *) = dlsym(h, "hao_metal_device"); begin = dlsym(h, "hao_metal_kernel_begin"); end = dlsym(h, "hao_metal_kernel_end"); fault = dlsym(h, "hao_metal_fault"); stats = dlsym(h, "hao_metal_copies_stats");
    struct sigaction a = {.sa_sigaction = on_fault, .sa_flags = SA_SIGINFO}; sigaction(SIGBUS, &a, NULL); sigaction(SIGSEGV, &a, NULL); suit((__bridge void *)d); }
  NSError *e = nil; id<MTLLibrary> l = [d newLibraryWithSource:source options:nil error:&e]; if (!l) { NSLog(@"%@", e); return 1; } q = [d newCommandQueue];
#define P(n) n = [d newComputePipelineStateWithFunction:[l newFunctionWithName:@#n] error:&e]
  P(look); P(look2); P(put); P(both); MTLRenderPipelineDescriptor *r = [MTLRenderPipelineDescriptor new]; r.vertexFunction = [l newFunctionWithName:@"turn"]; r.rasterizationEnabled = NO; turn = [d newRenderPipelineStateWithDescriptor:r error:&e]; if (!turn) { NSLog(@"%@", e); return 1; }
  index_ = [d newBufferWithLength:65536 options:0]; for (int i = 0; i < 16384; i++) ((uint32_t *)index_.contents)[i] = 16383 - i;
  int odd = corners(l); bad += odd; if (odd) printf("corners: %d wrong\n", odd);
  char name[] = "/tmp/hao_copies.XXXXXX"; int file = mkstemp(name); size_t big = 300000; char *data = malloc(big); for (size_t i = 0; i < big; i++) data[i] = (char)(i * 7 + i / 251); write(file, data, big); FILE *f = fopen(name, "r"); unlink(name);
  for (int k = 0; k < BUFS; k++) make(k);
  static work w[OPEN + 4]; keep = [NSMutableArray new]; int sent[4], ns = 0; double t0 = CFAbsoluteTimeGetCurrent();
  for (int round = 0; round < rounds; round++) @autoreleasepool {
    int free_ = -1; for (int k = 0; k < OPEN + 4; k++) if (!w[k].c) { free_ = k; break; }
    work *a = &w[free_]; a->c = [q commandBuffer]; encode(a, rnd(2));
    work *b = NULL; if (rnd(4) == 0) for (int k = 0; k < OPEN + 4; k++) if (!w[k].c) { b = &w[k]; b->c = [q commandBuffer]; encode(b, rnd(2)); break; }   /* two at once, sent in either order */
    if (rnd(100) < 25) { int k = rnd(BUFS); bool busy = false; for (int s = 0; s < ns; s++) busy |= w[sent[s]].uses >> k & 1; if (busy) { while (ns) check(&w[sent[--ns]]); } change(k, file, data, f); last[k] = 4; }     /* after encoding, before commit */
    if (rnd(3) == 0) encode(a, false);
    bool swap = b && rnd(2), early = b && !swap && rnd(2); if (early) [a->c enqueue];
    work *order[2] = {swap ? b : a, swap ? a : b}; for (int k = 0; k < 2; k++) if (order[k]) replay(order[k]);
    if (early) { [b->c commit]; [a->c commit]; } else for (int k = 0; k < 2; k++) if (order[k]) [order[k]->c commit];
    for (int k = 0; k < 2; k++) if (order[k]) { if (ns == 4) { check(&w[sent[0]]); memmove(sent, sent + 1, sizeof(int) * 3); ns--; } sent[ns++] = (int)(order[k] - w); }
    if (rnd(4) == 0) while (ns) check(&w[sent[--ns]]);
    if (rnd(200) == 0) { while (ns) check(&w[sent[--ns]]); make(rnd(BUFS)); }
    if (!ns) [keep removeAllObjects];
  }
  while (ns) check(&w[sent[--ns]]);
  printf("seed %llu: %ld results compared, %ld wrong, %.1f s", first, checked, bad, CFAbsoluteTimeGetCurrent() - t0);
  if (stats) { uint64_t s[6]; stats(s); printf("; copies %llu, used by %llu, faults %llu, filled at commit %llu, given up %llu, written by macOS %llu", s[0], s[1], s[2], s[3], s[4], s[5]); }
  puts(""); return bad != 0; } }
