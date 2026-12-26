/*
 * LOCAL ADDITION: libhao_metal.dylib, loaded when a program asks for a graphics processor and this Mac's is not one of Apple's.
 * Metal programs made for Apple's graphics processors, on another one.
 *
 * A fragment function on an Apple GPU may read what is in the render target already ("programmable blending": a parameter or a
 * member of a parameter with [[color(n)]]). For an AMD card the compiler of macOS takes such a program without a word, and the value
 * is always 0: a deferred renderer finds no surface in any pixel and the picture is black. What these cards can do is read the
 * target as a texture after a barrier (MTLBarrierScopeRenderTargets, made for this). So
 *  - in the source of a library such parameters become textures, read at the pixel's own place (hao_metal_rewrite);
 *  - a pipeline with such a fragment function gets the targets of its render pass as these textures, and each of its draws a barrier;
 *  - targets made from then on may be read by shaders.
 * One concurrent compute encoder after another: Metal keeps their order when both use a buffer or texture. AMD's driver does not (26.7:
 * every time in the test); a barrier as the first command of a concurrent encoder brings it back and costs nothing measurable. That
 * concurrent dispatches give wrong results on these cards was found by others: see NOTICE.md. No code of theirs is used here.
 * And textures that live only in tile memory (memoryless) become ordinary private ones: these cards have no tile memory.
 * Nothing is changed for an Apple GPU, and no draw goes through here in a program that never uses such a function. Not covered:
 * libraries compiled ahead (.metallib), targets with several samples or layers drawn at once.
 */
#include "metal_hooks.h"
#include <objc/runtime.h>
#include <objc/message.h>
#include <pthread.h>
#include <stdatomic.h>
#include <string.h>

/* ---------------------------------------------------------------- the source */
enum { FETCH_SLOT = 127, MAX_TARGETS = 8, MAX_STRUCTS = 64, MAX_PARTS = 32 };       /* target n is texture 127 - n: 128 exist */
typedef struct { const char *p, *e; } span;
typedef struct { char type[24], name[96]; int color; } target;                     /* color -1: the position */
typedef struct { char name[96]; target m[MAX_TARGETS + 1]; int n; } targets_of;

static bool word_char(char c) { return c == '_' || (c >= '0' && c <= '9') || (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z'); }
/* the next thing that is neither space nor comment nor a line of the preprocessor */
static const char *code(const char *p, const char *e, const char *begin)
{
    while (p < e) {
        if (*p == ' ' || *p == '\t' || *p == '\r' || *p == '\n') p++;
        else if (p + 1 < e && p[0] == '/' && p[1] == '/') while (p < e && *p != '\n') p++;
        else if (p + 1 < e && p[0] == '/' && p[1] == '*') { p += 2; while (p + 1 < e && !(p[0] == '*' && p[1] == '/')) p++; p = p + 2 < e ? p + 2 : e; }
        else if (*p == '#') {
            const char *q = p;
            while (q > begin && (q[-1] == ' ' || q[-1] == '\t')) q--;
            if (q > begin && q[-1] != '\n') return p;
            while (p < e && *p != '\n') p += (*p == '\\' && p + 1 < e) ? 2 : 1;
        } else return p;
    }
    return e;
}
static const char *skip(const char *p, const char *e)             /* behind one token */
{
    if (word_char(*p)) { while (p < e && word_char(*p)) p++; return p; }
    if (*p == '"') { for (p++; p < e && *p != '"'; p++) if (*p == '\\') p++; return p < e ? p + 1 : e; }
    return p + 1;
}
static bool is(span s, const char *w) { size_t n = strlen(w); return (size_t)(s.e - s.p) == n && !memcmp(s.p, w, n); }
static void put(char *to, size_t n, span s) { size_t k = (size_t)(s.e - s.p); if (k >= n) k = 0; memcpy(to, s.p, k); to[k] = 0; }
/* behind the bracket that closes the one at p */
static const char *closing(const char *p, const char *e, const char *begin)
{
    int deep = 0;
    while ((p = code(p, e, begin)) < e) {
        if (*p == '(' || *p == '[' || *p == '{') deep++;
        else if ((*p == ')' || *p == ']' || *p == '}') && !--deep) return p + 1;
        p = skip(p, e);
    }
    return NULL;
}
/* "TYPE NAME [[color(n)]] ..." in s: 1, also a position; 0: something else; -1: a target in a form not understood */
static int declaration(span s, const char *begin, target *t)
{
    span w[MAX_PARTS]; int n = 0, color = -2; bool other = false;
    for (const char *p = code(s.p, s.e, begin); p < s.e; p = code(p, s.e, begin)) {
        if (*p == '[' && p + 1 < s.e && p[1] == '[') {
            const char *q = closing(p, s.e, begin);
            if (!q) return 0;
            for (const char *a = p + 2; a < q; a = skip(a, q)) {
                a = code(a, q, begin);
                if (a >= q) break;
                span at = {a, skip(a, q)};
                if (is(at, "color")) { const char *d = code(at.e, q, begin); if (d < q && *d == '(') { d = code(d + 1, q, begin); color = d < q && *d >= '0' && *d <= '9' ? atoi(d) : -3; } }
                else if (is(at, "position")) color = -1;
            }
            p = q; continue;
        }
        const char *q = skip(p, s.e);
        if (!word_char(*p)) other = true;
        else if (!is((span){p, q}, "const") && !is((span){p, q}, "metal") && n < MAX_PARTS) w[n++] = (span){p, q};
        p = q;
    }
    if (color == -2) return 0;
    if (color == -3 || color >= MAX_TARGETS || other || n != 2) return color == -1 ? 0 : -1;
    put(t->type, sizeof t->type, w[0]); put(t->name, sizeof t->name, w[1]); t->color = color;
    return t->type[0] && t->name[0] ? 1 : -1;
}
static bool texel(const char *type, char *base, size_t n, const char **part)      /* half3: half, .xyz */
{
    static const char *const bases[] = {"float", "half", "uint", "int", "ushort", "short"}, *const parts[] = {".x", ".xy", ".xyz", ""};
    for (size_t k = 0; k < sizeof bases / sizeof *bases; k++) {
        const size_t l = strlen(bases[k]);
        if (strncmp(type, bases[k], l)) continue;
        if (type[l] && (type[l] < '2' || type[l] > '4' || type[l + 1])) continue;
        strlcpy(base, bases[k], n); *part = parts[type[l] ? type[l] - '1' : 0];
        return true;
    }
    return false;
}
/* The source with targets as textures; nil when it has no such function (or one in a form not understood). found: function -> bits. */
NSString *hao_metal_rewrite(NSString *source, NSMutableDictionary<NSString *, NSNumber *> *found)
{
    if ([source rangeOfString:@"color("].location == NSNotFound || [source rangeOfString:@"fragment"].location == NSNotFound) return nil;
    const char *const b = source.UTF8String, *const e = b ? b + strlen(b) : NULL;
    if (!b) return nil;
    targets_of *const st = calloc(MAX_STRUCTS, sizeof *st);
    if (!st) return nil;
    int nst = 0;
    NSMutableString *out = nil;
    const char *copied = b;
#define TEXT(a, z) ([[[NSString alloc] initWithBytes:(a) length:(NSUInteger)((z) - (a)) encoding:NSUTF8StringEncoding] autorelease] ?: @"")
    for (const char *p = code(b, e, b); p < e; p = code(p, e, b)) {
        const span w = {p, skip(p, e)};
        p = w.e;
        if (is(w, "struct")) {
            const char *q = code(p, e, b);
            if (q >= e || !word_char(*q)) continue;
            const span name = {q, skip(q, e)};
            q = code(name.e, e, b);
            if (q >= e || *q != '{') continue;                    /* a use, or one with a base */
            const char *const end = closing(q, e, b);
            if (!end) break;
            targets_of s = {.n = 0};
            put(s.name, sizeof s.name, name);
            for (const char *m = q + 1; m < end - 1;) {           /* its members, up to each ; outside brackets */
                const char *z = code(m, end - 1, b), *from = z;
                while (z < end - 1 && *z != ';') { z = *z == '(' || *z == '[' || *z == '{' ? closing(z, end, b) : skip(z, end - 1); if (!z) break; z = code(z, end - 1, b); }
                if (!z) break;
                if (s.n <= MAX_TARGETS && declaration((span){from, z}, b, &s.m[s.n]) == 1) s.n++;
                m = z + 1;
            }
            if (s.n && s.name[0] && nst < MAX_STRUCTS) st[nst++] = s;
            continue;                                             /* structs inside are found too */
        }
        if (!is(w, "fragment")) continue;
        span name = {NULL, NULL};                                 /* RESULT NAME ( */
        const char *q = code(p, e, b);
        while (q < e && *q != '(' && *q != ';' && *q != '{') {
            if (*q == '[') { q = closing(q, e, b); if (!q) break; q = code(q, e, b); continue; }
            if (word_char(*q)) name = (span){q, skip(q, e)};
            q = code(skip(q, e), e, b);
        }
        if (!q || q >= e || *q != '(' || !name.p) continue;
        const char *const list = q, *const list_end = closing(q, e, b), *body = list_end ? code(list_end, e, b) : NULL;
        while (body && body < e && *body == '[') { body = closing(body, e, b); if (body) body = code(body, e, b); }
        if (!body || body >= e || *body != '{') continue;
        NSMutableArray<NSString *> *keep = [NSMutableArray array];
        NSMutableString *start = [NSMutableString string];
        char position[200] = ""; unsigned bits = 0; bool bad = false; char types[MAX_TARGETS][24] = {{0}};
        for (const char *a = list + 1; a < list_end - 1 && !bad;) {
            const char *z = a; int angle = 0;
            while ((z = code(z, list_end - 1, b)) < list_end - 1 && (*z != ',' || angle)) {
                if (*z == '<') angle++; else if (*z == '>' && angle) angle--;
                z = *z == '(' || *z == '[' || *z == '{' ? closing(z, list_end, b) : skip(z, list_end - 1);
                if (!z) break;
            }
            if (!z) { bad = true; break; }
            const span par = {a, z};
            a = z + 1;
            target t; target *m = &t; int n = 1, s = -1; char var[96] = "";
            const int d = declaration(par, b, &t);
            if (d < 0) { bad = true; break; }
            if (d == 0) {                                         /* TYPE NAME, the type perhaps with A:: before it */
                span id[3] = {{0}}; int k = 0; bool stage_in = false, attribute = false, pointer = false;
                for (const char *x = code(par.p, par.e, b); x < par.e; x = code(skip(x, par.e), par.e, b)) {
                    if (*x == '[') { attribute = true; const char *y = closing(x, par.e, b); if (!y) break; stage_in = memmem(x, (size_t)(y - x), "stage_in", 8) != NULL; x = y - 1; continue; }
                    if (*x == '*' || *x == '&' || *x == '<') pointer = true;
                    if (!word_char(*x) || is((span){x, skip(x, par.e)}, "const")) continue;
                    id[k++ % 3] = (span){x, skip(x, par.e)};
                }
                if (k >= 2 && !pointer) {
                    char type[96]; put(type, sizeof type, id[(k - 2) % 3]); put(var, sizeof var, id[(k - 1) % 3]);
                    for (int x = nst - 1; x >= 0 && s < 0; x--) if (!strcmp(st[x].name, type)) s = x;
                }
                if (s >= 0 && stage_in)
                    for (int x = 0; x < st[s].n; x++) if (st[s].m[x].color < 0) snprintf(position, sizeof position, "%s.%s", var, st[s].m[x].name);
                if (s < 0 || attribute) { [keep addObject:TEXT(par.p, par.e)]; continue; }
                m = st[s].m; n = st[s].n;
                [start appendFormat:@" %@;", [TEXT(par.p, par.e) stringByReplacingOccurrencesOfString:@"const " withString:@""]];
            } else if (t.color < 0) { snprintf(position, sizeof position, "%s", t.name); [keep addObject:TEXT(par.p, par.e)]; continue; }
            for (int x = 0; x < n && !bad; x++) {
                char base[12]; const char *part;
                if (m[x].color < 0 || !texel(m[x].type, base, sizeof base, &part) || (types[m[x].color][0] && strcmp(types[m[x].color], base))) { bad = true; break; }
                strlcpy(types[m[x].color], base, sizeof types[0]); bits |= 1u << m[x].color;
                if (s >= 0) [start appendFormat:@" %s.%s = hao_target%d.read(hao_place)%s;", var, m[x].name, m[x].color, part];
                else [start appendFormat:@" %s %s = hao_target%d.read(hao_place)%s;", m[x].type, m[x].name, m[x].color, part];
            }
        }
        if (bad || !bits) continue;
        if (!position[0]) { [keep addObject:@" float4 hao_position [[position]]"]; strlcpy(position, "hao_position", sizeof position); }
        for (int k = 0; k < MAX_TARGETS; k++)
            if (bits & 1u << k) [keep addObject:[NSString stringWithFormat:@" metal::texture2d<%s, metal::access::read> hao_target%d [[texture(%d)]]", types[k], k, FETCH_SLOT - k]];
        if (!out) out = [NSMutableString stringWithCapacity:source.length + 1000];
        [out appendString:TEXT(copied, list + 1)];
        [out appendString:[keep componentsJoinedByString:@","]];
        [out appendString:TEXT(list_end - 1, body + 1)];
        [out appendFormat:@" const uint2 hao_place = uint2(%s.xy);%@", position, start];
        copied = p = body + 1;
        NSString *f = TEXT(name.p, name.e);
        found[f] = @(found[f].unsignedIntValue | bits);
    }
    if (out) [out appendString:TEXT(copied, e)];
#undef TEXT
    free(st);
    return out;
}

/* ---------------------------------------------------------------- the objects */
static pthread_mutex_t lock = PTHREAD_MUTEX_INITIALIZER;           /* for `readers` and `hooked` */
static NSMutableDictionary<NSString *, NSNumber *> *readers;       /* functions that read targets, of all libraries: bits */
static NSMutableSet *hooked;
static _Atomic bool reading;                                       /* a library with one has been made */
static _Atomic int passes;                                         /* encoders whose pipeline reads targets now */
static const char pipeline_key, pass_key;

@interface HaoMetalPass : NSObject { @public id<MTLTexture> picture[MAX_TARGETS]; bool active; } @end
@implementation HaoMetalPass
- (void)dealloc { if (active) atomic_fetch_sub(&passes, 1); for (int k = 0; k < MAX_TARGETS; k++) [picture[k] release]; [super dealloc]; }
@end

void hao_metal_hook(const char *who, id object, SEL sel, id (^make)(IMP was))
{
    const Class c = object_getClass(object);
    const Method m = class_getInstanceMethod(c, sel);
    if (!m) return;
    NSString *key = [NSString stringWithFormat:@"%s %p %s", who, (void *)c, sel_getName(sel)];
    pthread_mutex_lock(&lock);
    const bool new = ![hooked containsObject:key];
    if (new) [hooked addObject:key];
    pthread_mutex_unlock(&lock);
    if (new) class_replaceMethod(c, sel, imp_implementationWithBlock(make(method_getImplementation(m))), method_getTypeEncoding(m));
}
static void hook(id object, SEL sel, id (^make)(IMP was)) { hao_metal_hook("target", object, sel, make); }
static unsigned bits_of(NSString *function)
{
    if (!function) return 0;
    pthread_mutex_lock(&lock);
    const unsigned b = readers[function].unsignedIntValue;
    pthread_mutex_unlock(&lock);
    return b;
}
/* One picture of a texture, +1. A view keeps its texture, so it must not be kept by the texture itself: both would stay for ever. */
static id<MTLTexture> plain(id<MTLTexture> t, NSUInteger level, NSUInteger slice)
{
    if (t.textureType == MTLTextureType2D && !level && !slice) return [t retain];
    if (t.sampleCount > 1 || t.textureType == MTLTextureType3D) return nil;
    return [t newTextureViewWithPixelFormat:t.pixelFormat textureType:MTLTextureType2D levels:NSMakeRange(level, 1) slices:NSMakeRange(slice, 1)];
}
static inline void before_draw(id<MTLRenderCommandEncoder> x)
{
    if (!atomic_load_explicit(&passes, memory_order_relaxed)) return;
    HaoMetalPass *p = objc_getAssociatedObject(x, &pass_key);
    if (p && p->active) [x memoryBarrierWithScope:MTLBarrierScopeRenderTargets afterStages:MTLRenderStageFragment beforeStages:MTLRenderStageFragment];
}
static void hook_encoder(id<MTLRenderCommandEncoder> x)
{
    hook(x, @selector(setRenderPipelineState:), ^id(IMP was) { return [[^(id<MTLRenderCommandEncoder> s, id<MTLRenderPipelineState> state) {
        ((void (*)(id, SEL, id))was)(s, @selector(setRenderPipelineState:), state);
        HaoMetalPass *p = objc_getAssociatedObject(s, &pass_key);
        if (!p) return;
        const unsigned bits = [objc_getAssociatedObject(state, &pipeline_key) unsignedIntValue];
        if (p->active != (bits != 0)) { p->active = bits != 0; atomic_fetch_add(&passes, bits ? 1 : -1); }
        for (int k = 0; k < MAX_TARGETS; k++) if (bits & 1u << k && p->picture[k]) [s setFragmentTexture:p->picture[k] atIndex:(NSUInteger)(FETCH_SLOT - k)];
    } copy] autorelease]; });
    typedef MTLPrimitiveType PT; typedef NSUInteger N; typedef id<MTLBuffer> B; typedef MTLIndexType IT;
#define H(selector_, params, cast, args) { const SEL sel = selector_; hook(x, sel, ^id(IMP was) { return [[^ params { before_draw(s); ((void (*) cast)was) args; } copy] autorelease]; }); }
    H(@selector(drawPrimitives:vertexStart:vertexCount:), (id s, PT p, N a, N b), (id, SEL, PT, N, N), (s, sel, p, a, b))
    H(@selector(drawPrimitives:vertexStart:vertexCount:instanceCount:), (id s, PT p, N a, N b, N c), (id, SEL, PT, N, N, N), (s, sel, p, a, b, c))
    H(@selector(drawPrimitives:vertexStart:vertexCount:instanceCount:baseInstance:), (id s, PT p, N a, N b, N c, N d), (id, SEL, PT, N, N, N, N), (s, sel, p, a, b, c, d))
    H(@selector(drawPrimitives:indirectBuffer:indirectBufferOffset:), (id s, PT p, B f, N a), (id, SEL, PT, B, N), (s, sel, p, f, a))
    H(@selector(drawIndexedPrimitives:indexCount:indexType:indexBuffer:indexBufferOffset:), (id s, PT p, N a, IT t, B f, N b), (id, SEL, PT, N, IT, B, N), (s, sel, p, a, t, f, b))
    H(@selector(drawIndexedPrimitives:indexCount:indexType:indexBuffer:indexBufferOffset:instanceCount:), (id s, PT p, N a, IT t, B f, N b, N c), (id, SEL, PT, N, IT, B, N, N), (s, sel, p, a, t, f, b, c))
    H(@selector(drawIndexedPrimitives:indexCount:indexType:indexBuffer:indexBufferOffset:instanceCount:baseVertex:baseInstance:), (id s, PT p, N a, IT t, B f, N b, N c, NSInteger v, N d),
      (id, SEL, PT, N, IT, B, N, N, NSInteger, N), (s, sel, p, a, t, f, b, c, v, d))
    H(@selector(drawIndexedPrimitives:indexType:indexBuffer:indexBufferOffset:indirectBuffer:indirectBufferOffset:), (id s, PT p, IT t, B f, N a, B g, N b), (id, SEL, PT, IT, B, N, B, N), (s, sel, p, t, f, a, g, b))
#undef H
}
static void hook_drawing(id<MTLDevice> device)                     /* when the first such library is made */
{
    id<MTLCommandQueue> q = [device newCommandQueue];
    id<MTLCommandBuffer> c = [q commandBuffer];
    if (!c) { [q release]; return; }
    hook(c, @selector(renderCommandEncoderWithDescriptor:), ^id(IMP was) { return [[^id(id s, MTLRenderPassDescriptor *d) {
        id<MTLRenderCommandEncoder> x = ((id (*)(id, SEL, id))was)(s, @selector(renderCommandEncoderWithDescriptor:), d);
        if (!x) return x;
        hook_encoder(x);
        HaoMetalPass *p = [HaoMetalPass new];
        for (NSUInteger k = 0; k < MAX_TARGETS; k++) {
            MTLRenderPassColorAttachmentDescriptor *a = d.colorAttachments[k];
            if (a.texture) p->picture[k] = plain(a.texture, a.level, a.slice);
        }
        objc_setAssociatedObject(x, &pass_key, p, OBJC_ASSOCIATION_RETAIN_NONATOMIC);
        [p release];
        return x;
    } copy] autorelease]; });
    [q release];
}
/* A barrier for buffers alone lets the next dispatch start too early on AMD (26.7: over 90 of 100 in the test), one for resources too;
 * one that names textures as well holds. */
enum { ALL_SCOPES = MTLBarrierScopeBuffers | MTLBarrierScopeTextures };
static id concurrent(id<MTLComputeCommandEncoder> x)
{
    static _Atomic(Class) last;
    if (!x) return x;
    if (atomic_exchange(&last, object_getClass(x)) != object_getClass(x)) {
        hook(x, @selector(memoryBarrierWithScope:), ^id(IMP was) { return [[^(id s, MTLBarrierScope scope) {
            ((void (*)(id, SEL, MTLBarrierScope))was)(s, @selector(memoryBarrierWithScope:), scope | ALL_SCOPES);
        } copy] autorelease]; });
        hook(x, @selector(memoryBarrierWithResources:count:), ^id(IMP was) { return [[^(id s, const id *resources, NSUInteger n) {
            ((void (*)(id, SEL, const id *, NSUInteger))was)(s, @selector(memoryBarrierWithResources:count:), resources, n);
            [(id<MTLComputeCommandEncoder>)s memoryBarrierWithScope:ALL_SCOPES];
        } copy] autorelease]; });
    }
    [x memoryBarrierWithScope:ALL_SCOPES];
    return x;
}
static void hook_computing(id<MTLDevice> device)
{
    id<MTLCommandQueue> q = [device newCommandQueue];
    id<MTLCommandBuffer> c = [q commandBuffer];
    if (c) {
        hook(c, @selector(computeCommandEncoderWithDispatchType:), ^id(IMP was) { return [[^id(id s, MTLDispatchType t) {
            id<MTLComputeCommandEncoder> x = ((id (*)(id, SEL, MTLDispatchType))was)(s, @selector(computeCommandEncoderWithDispatchType:), t);
            return t == MTLDispatchTypeConcurrent ? concurrent(x) : x;
        } copy] autorelease]; });
        hook(c, @selector(computeCommandEncoderWithDescriptor:), ^id(IMP was) { return [[^id(id s, MTLComputePassDescriptor *d) {
            id<MTLComputeCommandEncoder> x = ((id (*)(id, SEL, id))was)(s, @selector(computeCommandEncoderWithDescriptor:), d);
            return d.dispatchType == MTLDispatchTypeConcurrent ? concurrent(x) : x;
        } copy] autorelease]; });
    }
    [q release];
}
static id marked(id state, MTLRenderPipelineDescriptor *d)
{
    const unsigned b = state && atomic_load(&reading) ? bits_of(d.fragmentFunction.name) : 0;
    if (b) objc_setAssociatedObject(state, &pipeline_key, @(b), OBJC_ASSOCIATION_RETAIN);
    return state;
}
/* the source to compile, +1 */
static NSString *source_for(id<MTLDevice> device, NSString *source)
{
    if (!source) return nil;
    NSString *result;
    @autoreleasepool {
        NSMutableDictionary *found = [NSMutableDictionary dictionary];
        NSString *const new = hao_metal_rewrite(source, found);
        if (new) {
            pthread_mutex_lock(&lock);
            for (NSString *k in found) readers[k] = @(readers[k].unsignedIntValue | [found[k] unsignedIntValue]);
            pthread_mutex_unlock(&lock);
            atomic_store(&reading, true);
            hook_drawing(device);
        }
        result = [new ?: source retain];
    }
    return result;
}
static MTLTextureDescriptor *suited(MTLTextureDescriptor *d)       /* +1 */
{
    const bool tile = d.storageMode == MTLStorageModeMemoryless;
    const bool read = atomic_load(&reading) && d.usage & MTLTextureUsageRenderTarget && !(d.usage & MTLTextureUsageShaderRead) && d.usage != MTLTextureUsageUnknown;
    if (!d || (!tile && !read)) return [d retain];
    d = [d copy];
    if (tile) d.storageMode = MTLStorageModePrivate;
    if (read || (tile && d.usage != MTLTextureUsageUnknown)) d.usage |= MTLTextureUsageShaderRead;
    return d;
}

/* For each device an app gets from Metal (libhao, metal_gate.c). */
__attribute__((visibility("default"))) void hao_metal_device(id<MTLDevice> d)
{
    if (!d || [d supportsFamily:MTLGPUFamilyApple1]) return;
    static dispatch_once_t once;
    dispatch_once(&once, ^{ readers = [NSMutableDictionary new]; hooked = [NSMutableSet new]; });
    @autoreleasepool {
        hook_computing(d);
        hao_metal_copies(d);
        hook(d, @selector(newLibraryWithSource:options:error:), ^id(IMP was) { return [[^id(id s, NSString *source, id options, NSError **e) {
            NSString *t = source_for(s, source);
            id l = ((id (*)(id, SEL, id, id, NSError **))was)(s, @selector(newLibraryWithSource:options:error:), t, options, e);
            [t release];
            return l;
        } copy] autorelease]; });
        hook(d, @selector(newLibraryWithSource:options:completionHandler:), ^id(IMP was) { return [[^(id s, NSString *source, id options, id done) {
            NSString *t = source_for(s, source);
            ((void (*)(id, SEL, id, id, id))was)(s, @selector(newLibraryWithSource:options:completionHandler:), t, options, done);
            [t release];
        } copy] autorelease]; });
        hook(d, @selector(newTextureWithDescriptor:), ^id(IMP was) { return [[^id(id s, MTLTextureDescriptor *a) {
            MTLTextureDescriptor *b = suited(a);
            id t = ((id (*)(id, SEL, id))was)(s, @selector(newTextureWithDescriptor:), b);
            [b release];
            return t;
        } copy] autorelease]; });
        hook(d, @selector(newRenderPipelineStateWithDescriptor:error:), ^id(IMP was) { return [[^id(id s, id a, NSError **e) {
            return marked(((id (*)(id, SEL, id, NSError **))was)(s, @selector(newRenderPipelineStateWithDescriptor:error:), a, e), a);
        } copy] autorelease]; });
        hook(d, @selector(newRenderPipelineStateWithDescriptor:options:reflection:error:), ^id(IMP was) { return [[^id(id s, id a, NSUInteger o, void *r, NSError **e) {
            return marked(((id (*)(id, SEL, id, NSUInteger, void *, NSError **))was)(s, @selector(newRenderPipelineStateWithDescriptor:options:reflection:error:), a, o, r, e), a);
        } copy] autorelease]; });
        hook(d, @selector(newRenderPipelineStateWithDescriptor:completionHandler:), ^id(IMP was) { return [[^(id s, id a, MTLNewRenderPipelineStateCompletionHandler done) {
            MTLRenderPipelineDescriptor *k = [[a copy] autorelease];
            ((void (*)(id, SEL, id, id))was)(s, @selector(newRenderPipelineStateWithDescriptor:completionHandler:), a, ^(id<MTLRenderPipelineState> p, NSError *e) { done(marked(p, k), e); });
        } copy] autorelease]; });
        hook(d, @selector(newRenderPipelineStateWithDescriptor:options:completionHandler:), ^id(IMP was) { return [[^(id s, id a, NSUInteger o, MTLNewRenderPipelineStateWithReflectionCompletionHandler done) {
            MTLRenderPipelineDescriptor *k = [[a copy] autorelease];
            ((void (*)(id, SEL, id, NSUInteger, id))was)(s, @selector(newRenderPipelineStateWithDescriptor:options:completionHandler:), a, o,
                ^(id<MTLRenderPipelineState> p, MTLRenderPipelineReflection *r, NSError *e) { done(marked(p, k), r, e); });
        } copy] autorelease]; });
    }
}
#ifdef TRY_REWRITE                                                  /* tests/metal.sh: file in, source out */
int main(int c, char **v)
{
    @autoreleasepool {
        NSMutableDictionary *f = [NSMutableDictionary dictionary];
        NSString *s = hao_metal_rewrite([NSString stringWithContentsOfFile:@(v[c - 1]) encoding:NSUTF8StringEncoding error:nil], f);
        fprintf(stderr, "%s\n", s ? f.description.UTF8String : "unchanged");
        if (s) fputs(s.UTF8String, stdout);
    }
}
#endif
