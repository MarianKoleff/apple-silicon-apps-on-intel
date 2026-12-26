// Fragment functions that read the render target, on any graphics processor: prints what the last pixel got.
// In one pass: a first draw writes 7 to target 1 (a slice of an array) and 0.25 to target 0; a second one reads both and writes.
#import <Foundation/Foundation.h>
#import <Metal/Metal.h>
static NSString *const source = @"#include <metal_stdlib>\nusing namespace metal;\n"
"struct V { float4 at [[position]]; float2 uv; };\n"
"vertex V v(uint i [[vertex_id]]) { V o; o.uv = float2(i & 1, i >> 1) * 2; o.at = float4(o.uv * 2 - 1, 0, 1); return o; }\n"
"struct Out { float4 c [[color(0)]]; uint n [[color(1)]]; };\n"
"fragment Out first(V in [[stage_in]]) { Out o; o.c = float4(0.25, 0.5, 0, 1); o.n = 7 + uint(in.at.x); return o; }\n"
"struct Ctx { struct In { uint n [[color(1)]] [[raster_order_group(0)]]; /* , ) */ float4 c [[color(0)]]; }; };\n"
"fragment float4 second(Ctx::In in, V v [[stage_in]], constant float &k [[buffer(0)]]) { return float4(in.c.xy * k, float(in.n) / 100, 1); }\n"
"fragment half4 third(half4 c [[color(0)]], uint n [[color(1), raster_order_group(0)]]) { return half4(c.xyz + half3(0.125h), n == 10 ? 1 : 0); }\n";
static NSString *const chain = @"#include <metal_stdlib>\nusing namespace metal;\n"
"kernel void b(device const uint *a [[buffer(0)]], device uint *o [[buffer(1)]], uint i [[thread_position_in_grid]]) { uint x = a[262143 - i]; for (uint k = 0; k < (i & 255u); k++) x = x * 3 + 1; o[i] = x + a[i * 7919u % 262144]; }\n"
"kernel void t(texture2d<uint, access::read> a [[texture(0)]], texture2d<uint, access::write> o [[texture(1)]], uint2 at [[thread_position_in_grid]]) { uint i = at.y * 512 + at.x, x = a.read(511 - at).x; for (uint k = 0; k < (i & 255u); k++) x = x * 3 + 1; i = i * 7919u % 262144; o.write(uint4(x + a.read(uint2(i % 512, i / 512)).x), at); }\n";
// Twenty steps, each reads what the last one wrote, one concurrent encoder each: how many of 10 rounds are wrong. kind 0 buffers, 1 the
// same with a descriptor, 2 textures, 3 a command buffer each
static int chained(id<MTLDevice> d, id<MTLCommandQueue> q, int kind) {
    enum { N = 1 << 18 }; static uint32_t A[2][N]; int wrong = 0; NSError *e = nil; id<MTLLibrary> l = [d newLibraryWithSource:chain options:nil error:&e];
    id<MTLComputePipelineState> s = [d newComputePipelineStateWithFunction:[l newFunctionWithName:kind == 2 ? @"t" : @"b"] error:&e]; if (!s) { puts(e.localizedDescription.UTF8String); return -1; }
    for (uint32_t i = 0; i < N; i++) A[0][i] = i;
    for (int j = 0; j < 20; j++) for (uint32_t i = 0; i < N; i++) { uint32_t x = A[j & 1][N - 1 - i]; for (uint32_t k = 0; k < (i & 255); k++) x = x * 3 + 1; A[!(j & 1)][i] = x + A[j & 1][i * 7919u % N]; }
    MTLTextureDescriptor *a = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:MTLPixelFormatR32Uint width:512 height:512 mipmapped:NO]; a.usage = MTLTextureUsageShaderRead | MTLTextureUsageShaderWrite; a.storageMode = MTLStorageModePrivate;
    for (int r = 0; r < 10; r++) { @autoreleasepool {
        id<MTLBuffer> h = [d newBufferWithLength:N * 4 options:0], b[2]; id<MTLTexture> t[2]; for (uint32_t i = 0; i < N; i++) ((uint32_t *)h.contents)[i] = i;
        for (int k = 0; k < 2; k++) { b[k] = [d newBufferWithLength:N * 4 options:MTLResourceStorageModePrivate]; t[k] = [d newTextureWithDescriptor:a]; }
        id<MTLCommandBuffer> c = [q commandBuffer]; id<MTLBlitCommandEncoder> w = [c blitCommandEncoder]; [w copyFromBuffer:h sourceOffset:0 toBuffer:b[0] destinationOffset:0 size:N * 4];
        [w copyFromBuffer:h sourceOffset:0 sourceBytesPerRow:2048 sourceBytesPerImage:N * 4 sourceSize:MTLSizeMake(512, 512, 1) toTexture:t[0] destinationSlice:0 destinationLevel:0 destinationOrigin:MTLOriginMake(0, 0, 0)]; [w endEncoding];
        for (int j = 0; j < 20; j++) { MTLComputePassDescriptor *p = [MTLComputePassDescriptor computePassDescriptor]; p.dispatchType = MTLDispatchTypeConcurrent;
            id<MTLComputeCommandEncoder> x = kind == 1 ? [c computeCommandEncoderWithDescriptor:p] : [c computeCommandEncoderWithDispatchType:MTLDispatchTypeConcurrent]; [x setComputePipelineState:s];
            if (kind == 2) { [x setTexture:t[j & 1] atIndex:0]; [x setTexture:t[!(j & 1)] atIndex:1]; [x dispatchThreads:MTLSizeMake(512, 512, 1) threadsPerThreadgroup:MTLSizeMake(8, 8, 1)]; }
            else { [x setBuffer:b[j & 1] offset:0 atIndex:0]; [x setBuffer:b[!(j & 1)] offset:0 atIndex:1]; [x dispatchThreads:MTLSizeMake(N, 1, 1) threadsPerThreadgroup:MTLSizeMake(64, 1, 1)]; }
            [x endEncoding]; if (kind == 3) { [c commit]; c = [q commandBuffer]; } }
        w = [c blitCommandEncoder];
        if (kind == 2) [w copyFromTexture:t[0] sourceSlice:0 sourceLevel:0 sourceOrigin:MTLOriginMake(0, 0, 0) sourceSize:MTLSizeMake(512, 512, 1) toBuffer:h destinationOffset:0 destinationBytesPerRow:2048 destinationBytesPerImage:N * 4];
        else [w copyFromBuffer:b[0] sourceOffset:0 toBuffer:h destinationOffset:0 size:N * 4];
        [w endEncoding]; [c commit]; [c waitUntilCompleted]; wrong += memcmp(h.contents, A[0], N * 4) != 0; } }
    return wrong;
}
// One concurrent encoder, a barrier after every step: 32 times written, then read. kind 0 for all buffers, 1 for this one
static int barred(id<MTLDevice> d, id<MTLCommandQueue> q, int kind) {
    enum { STEPS = 32, N = 16384 }; int wrong = 0; NSError *e = nil;
    id<MTLLibrary> l = [d newLibraryWithSource:@"#include <metal_stdlib>\nusing namespace metal;\nkernel void put(device uint *a [[buffer(0)]], constant uint &v [[buffer(2)]], uint i [[thread_position_in_grid]]) { a[i] = i * v; }\n"
        "kernel void look(device const uint *a [[buffer(0)]], device uint *o [[buffer(1)]], uint i [[thread_position_in_grid]]) { uint s = i; for (uint k = i; k < 16384; k += 256) s = s * 31 + a[k]; o[i] = s; }\n" options:nil error:&e];
    id<MTLComputePipelineState> put = [d newComputePipelineStateWithFunction:[l newFunctionWithName:@"put"] error:&e], look = [d newComputePipelineStateWithFunction:[l newFunctionWithName:@"look"] error:&e]; if (!put || !look) return -1;
    id<MTLBuffer> a = [d newBufferWithLength:N * 4 options:0], o = [d newBufferWithLength:STEPS * 1024 options:0]; const id<MTLResource> only[1] = {a};
    for (uint32_t r = 0; r < 20; r++) @autoreleasepool {
        id<MTLCommandBuffer> c = [q commandBuffer]; id<MTLComputeCommandEncoder> x = [c computeCommandEncoderWithDispatchType:MTLDispatchTypeConcurrent];
        for (uint32_t j = 0; j < STEPS; j++) for (int part = 0; part < 2; part++) {
            const uint32_t v = r * 1000 + j * 7 + 1; [x setComputePipelineState:part ? look : put]; [x setBuffer:a offset:0 atIndex:0]; [x setBuffer:o offset:j * 1024 atIndex:1]; [x setBytes:&v length:4 atIndex:2];
            [x dispatchThreads:MTLSizeMake(part ? 256 : N, 1, 1) threadsPerThreadgroup:MTLSizeMake(32, 1, 1)];
            if (kind) [x memoryBarrierWithResources:only count:1]; else [x memoryBarrierWithScope:MTLBarrierScopeBuffers]; }
        [x endEncoding]; [c commit]; [c waitUntilCompleted];
        for (uint32_t j = 0; j < STEPS; j++) for (uint32_t i = 0; i < 256; i++) { uint32_t s = i; for (uint32_t k = i; k < N; k += 256) s = s * 31 + k * (r * 1000 + j * 7 + 1); if (((uint32_t *)o.contents)[j * 256 + i] != s) { wrong++; break; } } }
    return wrong;
}
int main(void) { @autoreleasepool {
    id<MTLDevice> d = MTLCreateSystemDefaultDevice(); if (!d) { puts("no graphics processor"); return 0; }
    NSError *e = nil; id<MTLLibrary> l = [d newLibraryWithSource:source options:nil error:&e]; if (!l) { puts(e.localizedDescription.UTF8String); return 1; }
    MTLTextureDescriptor *a = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:MTLPixelFormatRGBA32Float width:8 height:8 mipmapped:NO]; a.usage = MTLTextureUsageRenderTarget; a.storageMode = MTLStorageModePrivate;
    id<MTLTexture> c = [d newTextureWithDescriptor:a]; a.pixelFormat = MTLPixelFormatR32Uint; a.textureType = MTLTextureType2DArray; a.arrayLength = 3; id<MTLTexture> n = [d newTextureWithDescriptor:a];
    MTLRenderPipelineDescriptor *p = [MTLRenderPipelineDescriptor new]; p.vertexFunction = [l newFunctionWithName:@"v"]; p.colorAttachments[0].pixelFormat = c.pixelFormat; p.colorAttachments[1].pixelFormat = n.pixelFormat;
    id<MTLRenderPipelineState> s[3]; int k = 0;
    for (NSString *f in @[@"first", @"second", @"third"]) { p.fragmentFunction = [l newFunctionWithName:f]; if (k) p.colorAttachments[1].writeMask = 0; s[k] = [d newRenderPipelineStateWithDescriptor:p error:&e]; if (!s[k++]) { puts(e.localizedDescription.UTF8String); return 1; } }
    id<MTLCommandQueue> q = [d newCommandQueue]; id<MTLCommandBuffer> b = [q commandBuffer];
    MTLRenderPassDescriptor *r = [MTLRenderPassDescriptor renderPassDescriptor];
    for (int t = 0; t < 2; t++) { r.colorAttachments[t].texture = t ? n : c; r.colorAttachments[t].loadAction = MTLLoadActionClear; r.colorAttachments[t].storeAction = MTLStoreActionStore; } r.colorAttachments[1].slice = 2;
    id<MTLRenderCommandEncoder> x = [b renderCommandEncoderWithDescriptor:r]; float two = 2;
    for (k = 0; k < 3; k++) { [x setRenderPipelineState:s[k]]; [x setFragmentBytes:&two length:4 atIndex:0]; [x drawPrimitives:MTLPrimitiveTypeTriangle vertexStart:0 vertexCount:3]; if (k == 2) [x drawPrimitives:MTLPrimitiveTypeTriangle vertexStart:0 vertexCount:3]; }
    [x endEncoding];
    id<MTLBuffer> out = [d newBufferWithLength:8 * 8 * 16 options:MTLResourceStorageModeShared]; id<MTLBlitCommandEncoder> w = [b blitCommandEncoder];
    [w copyFromTexture:c sourceSlice:0 sourceLevel:0 sourceOrigin:MTLOriginMake(0, 0, 0) sourceSize:MTLSizeMake(8, 8, 1) toBuffer:out destinationOffset:0 destinationBytesPerRow:128 destinationBytesPerImage:1024]; [w endEncoding]; [b commit]; [b waitUntilCompleted];
    const float *f = (const float *)out.contents; for (k = 2; k < 5; k++) printf("%g %g %g %g\n", f[4 * k], f[4 * k + 1], f[4 * k + 2], f[4 * k + 3]);
    for (k = 0; k < 4; k++) printf("chain %d: %d wrong\n", k, chained(d, q, k));
    for (k = 0; k < 2; k++) printf("barrier %d: %d wrong\n", k, barred(d, q, k));
} }
