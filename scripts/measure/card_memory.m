/* What copies in the graphics card's memory bring (runtime/src/metal_copies.m): programs that keep everything in shared buffers, as on
 * Apple silicon. ./card_memory [LIBRARY [GB]], GB: as if the card had only so much; an Intel build tests a libhao_metal.dylib alone. Milliseconds per picture or token, median.
 * ./card_memory best: without a library, all still data in the card's memory from the start: what this card can gain at most. */
#import <Foundation/Foundation.h>
#import <Metal/Metal.h>
#include <dlfcn.h>
#include <signal.h>
static NSString *const source = @"#include <metal_stdlib>\nusing namespace metal;\n"
"kernel void rows(device const half4 *w [[buffer(0)]], device const float *v [[buffer(1)]], device float *o [[buffer(2)]], constant uint &n [[buffer(3)]], uint i [[thread_position_in_grid]]) {\n"
" float s = 0; for (uint k = 0; k < n / 4; k++) s += dot(float4(w[i * (n / 4) + k]), float4(v[k*4], v[k*4+1], v[k*4+2], v[k*4+3])); o[i] = s; }\n"
"struct V { packed_float3 p, n; float2 t; }; struct F { float4 p [[position]]; float3 n; };\n"
"vertex F place(uint i [[vertex_id]], uint k [[instance_id]], device const V *v [[buffer(0)]], constant float4 &m [[buffer(1)]]) { F f; float3 p = float3(v[i].p); f.p = float4(p.xy * m.x + m.zw * float(k), p.z * 0.5 + 0.5, 1); f.n = float3(v[i].n) + v[i].t.x; return f; }\n"
"fragment float4 light(F f [[stage_in]]) { return float4(normalize(f.n) * 0.5 + 0.5, 1); }\n";
static bool (*fault)(uintptr_t); static void on_fault(int s, siginfo_t *i, void *c) { (void)c; if (!fault || !fault((uintptr_t)i->si_addr)) signal(s, SIG_DFL); }
static int order(const void *a, const void *b) { double x = *(const double *)a - *(const double *)b; return x < 0 ? -1 : x > 0; }
static id<MTLDevice> d; static id<MTLCommandQueue> q; static size_t (*size)(void); static void (*stats)(uint64_t *);
static void result(const char *what, double *t, double *g, int n, double sum) { double first = t[0]; qsort(t, n, sizeof *t, order); qsort(g, n, sizeof *g, order); printf("%-46s %8.2f ms   on the card %8.2f ms   first %7.1f   check %.6g", what, t[n / 2], g[n / 2], first, sum); if (size) { uint64_t s[6]; stats(s); printf("   copies now %zu MB, made %llu", size() >> 20, s[0]); } puts(""); }
#define TIMED(n, body, name, check) do { double t[n], g[n]; int done = 0; const double from = CFAbsoluteTimeGetCurrent(); for (int k = 0; k < n && (k < 12 || CFAbsoluteTimeGetCurrent() - from < 10); k++, done++) @autoreleasepool { double a = CFAbsoluteTimeGetCurrent(); id<MTLCommandBuffer> c = [q commandBuffer]; body; [c commit]; [c waitUntilCompleted]; t[k] = (CFAbsoluteTimeGetCurrent() - a) * 1e3; g[k] = (c.GPUEndTime - c.GPUStartTime) * 1e3; } result(name, t, g, done, check); } while (0)
static bool best; static id<MTLBuffer> settled(id<MTLBuffer> b) { if (!best) return b; id<MTLBuffer> c = [d newBufferWithLength:b.length options:MTLResourceStorageModePrivate]; id<MTLCommandBuffer> k = [q commandBuffer]; id<MTLBlitCommandEncoder> x = [k blitCommandEncoder]; [x copyFromBuffer:b sourceOffset:0 toBuffer:c destinationOffset:0 size:b.length]; [x endEncoding]; [k commit]; [k waitUntilCompleted]; return c; }
int main(int argc, char **argv) { @autoreleasepool {
  for (id<MTLDevice> x in MTLCopyAllDevices()) if (!d && !x.hasUnifiedMemory) d = x;
  if (!d) { puts("no separate graphics card"); return 0; }
  printf("%s\n", d.name.UTF8String);
  best = argc > 1 && !strcmp(argv[1], "best"); if (argc > 1 && !best) { void *h = dlopen(argv[1], RTLD_NOW); fault = dlsym(h, "hao_metal_fault"); struct sigaction a = {.sa_sigaction = on_fault, .sa_flags = SA_SIGINFO}; sigaction(SIGBUS, &a, NULL); ((void (*)(void *))dlsym(h, "hao_metal_device"))((__bridge void *)d);
    size = dlsym(h, "hao_metal_copies_size"); stats = dlsym(h, "hao_metal_copies_stats"); void (*card)(size_t) = dlsym(h, "hao_metal_copies_card"); if (argc > 2 && card) card((size_t)atoi(argv[2]) << 30); }
  q = [d newCommandQueue]; NSError *e = nil; id<MTLLibrary> l = [d newLibraryWithSource:source options:nil error:&e]; if (!l) { NSLog(@"%@", e); return 1; }
  id<MTLComputePipelineState> rows = [d newComputePipelineStateWithFunction:[l newFunctionWithName:@"rows"] error:&e];
  { /* a language model of about 1 GB: 32 layers of weights, one token */
    enum { LAYERS = 32, N = 4096 }; id<MTLBuffer> w[LAYERS], v[2] = {[d newBufferWithLength:N * 4 options:0], [d newBufferWithLength:N * 4 options:0]};
    for (int k = 0; k < LAYERS; k++) { w[k] = [d newBufferWithLength:N * N * 2 options:0]; uint16_t *p = w[k].contents; for (size_t i = 0; i < N * N; i++) p[i] = (uint16_t)((0x0c00 + (i * 2654435761u + k >> 20 & 0x3ff))); }
    for (int k = 0; k < LAYERS; k++) w[k] = settled(w[k]);
    uint32_t n = N; TIMED(60, { for (int i = 0; i < N; i++) ((float *)v[0].contents)[i] = 1; id<MTLComputeCommandEncoder> x = [c computeCommandEncoder]; [x setComputePipelineState:rows]; for (int j = 0; j < LAYERS; j++) { [x setBuffer:w[j] offset:0 atIndex:0]; [x setBuffer:v[j & 1] offset:0 atIndex:1]; [x setBuffer:v[~j & 1] offset:0 atIndex:2]; [x setBytes:&n length:4 atIndex:3]; [x dispatchThreads:MTLSizeMake(N, 1, 1) threadsPerThreadgroup:MTLSizeMake(64, 1, 1)]; } [x endEncoding]; }, "language model, 1 GB, one token", ((float *)v[0].contents)[7]); }
  MTLRenderPipelineDescriptor *r = [MTLRenderPipelineDescriptor new]; r.vertexFunction = [l newFunctionWithName:@"place"]; r.fragmentFunction = [l newFunctionWithName:@"light"]; r.colorAttachments[0].pixelFormat = MTLPixelFormatBGRA8Unorm; r.depthAttachmentPixelFormat = MTLPixelFormatDepth32Float;
  id<MTLRenderPipelineState> draw = [d newRenderPipelineStateWithDescriptor:r error:&e]; if (!draw) { NSLog(@"%@", e); return 1; }
  MTLTextureDescriptor *t = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:MTLPixelFormatBGRA8Unorm width:2560 height:1440 mipmapped:NO]; t.usage = MTLTextureUsageRenderTarget; t.storageMode = MTLStorageModePrivate; id<MTLTexture> color = [d newTextureWithDescriptor:t]; t.pixelFormat = MTLPixelFormatDepth32Float; id<MTLTexture> depth = [d newTextureWithDescriptor:t];
  MTLDepthStencilDescriptor *z = [MTLDepthStencilDescriptor new]; z.depthCompareFunction = MTLCompareFunctionLess; z.depthWriteEnabled = YES; id<MTLDepthStencilState> ds = [d newDepthStencilStateWithDescriptor:z];
  MTLRenderPassDescriptor *p = [MTLRenderPassDescriptor new]; p.colorAttachments[0].texture = color; p.colorAttachments[0].loadAction = MTLLoadActionClear; p.colorAttachments[0].storeAction = MTLStoreActionStore; p.depthAttachment.texture = depth; p.depthAttachment.loadAction = MTLLoadActionClear;
  enum { SIDE = 1024, VERTS = SIDE * SIDE, IND = (SIDE - 1) * (SIDE - 1) * 6 }; id<MTLBuffer> vb[3], ib = [d newBufferWithLength:IND * 4ul options:0]; for (int k = 0; k < 3; k++) { vb[k] = [d newBufferWithLength:VERTS * 32ul options:0]; float *f = vb[k].contents; for (int i = 0; i < VERTS; i++) { float x = i % SIDE / 512.f - 1, y = i / SIDE / 512.f - 1; float a[8] = {x, y, (x * x + y * y) / 3, x, y, .5f, x, y}; memcpy(f + i * 8, a, 32); } }
  { uint32_t *f = ib.contents; for (int y = 0; y < SIDE - 1; y++) for (int x = 0; x < SIDE - 1; x++) { uint32_t i = y * SIDE + x, a[6] = {i, i + 1, i + SIDE, i + 1, i + SIDE + 1, i + SIDE}; memcpy(f, a, 24); f += 6; } }
  id<MTLBuffer> still = settled(vb[0]); ib = settled(ib);
  float m[4] = {.6f, 0, .1f, .1f};
#define SCENE(vertices, instances) { id<MTLRenderCommandEncoder> x = [c renderCommandEncoderWithDescriptor:p]; [x setRenderPipelineState:draw]; [x setDepthStencilState:ds]; [x setVertexBuffer:vertices offset:0 atIndex:0]; [x setVertexBytes:m length:16 atIndex:1]; [x drawIndexedPrimitives:MTLPrimitiveTypeTriangle indexCount:IND indexType:MTLIndexTypeUInt32 indexBuffer:ib indexBufferOffset:0 instanceCount:instances]; [x endEncoding]; }
  TIMED(120, SCENE(still, 3), "still model, 2 million triangles x 3", 0.0);
  TIMED(120, { memset((char *)vb[k % 3].contents + 4096 * (k % 100), 0, 64); SCENE(vb[k % 3], 1) }, "model changed for every picture", 0.0);
  { enum { SMALL = 20000 }; id<MTLBuffer> s = [d newBufferWithLength:4096 options:0]; id<MTLBuffer> si = [d newBufferWithLength:4096 options:0]; for (int i = 0; i < 1024; i++) ((uint32_t *)si.contents)[i] = i % 100;
    TIMED(60, { id<MTLRenderCommandEncoder> x = [c renderCommandEncoderWithDescriptor:p]; [x setRenderPipelineState:draw]; [x setDepthStencilState:ds]; [x setVertexBytes:m length:16 atIndex:1]; for (int j = 0; j < SMALL; j++) { [x setVertexBuffer:s offset:(j & 7) * 256 atIndex:0]; [x drawIndexedPrimitives:MTLPrimitiveTypeTriangle indexCount:3 indexType:MTLIndexTypeUInt32 indexBuffer:si indexBufferOffset:0]; } [x endEncoding]; }, "20,000 tiny draws", 0.0); }
} }
