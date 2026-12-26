/*
 * hao — register a guest image's Swift metadata with the native runtime.
 * The native Swift runtime learns about dyld-loaded images through image
 * callbacks; guest images are not loaded by dyld, so their protocol
 * conformances, type metadata records and protocol descriptors are handed
 * over explicitly (the same entry points static linking uses). Records are
 * relative pointers, valid wherever the guest image is mapped.
 */
#include "hao/runtime.h"
#include <dlfcn.h>
#include <mach/mach.h>
#include <mach/mach_vm.h>
#include <stdint.h>
#include <string.h>
#include <stdio.h>
#include <stdlib.h>
#include <sys/mman.h>
#include <unistd.h>
#include <limits.h>

typedef void (*reg_fn)(const void *begin, const void *end);

/* A finite binary16 magnitude in units of 2^-24 (one subnormal step). */
static uint64_t half_units(unsigned magnitude)
{
    unsigned exponent = magnitude >> 10, fraction = magnitude & 1023;
    return exponent ? (uint64_t)(1024 + fraction) << (exponent - 1) : fraction;
}

static void half_description(uint16_t bits, char out[32])
{
    unsigned magnitude = bits & 0x7fff;
    const char *sign = bits & 0x8000 ? "-" : "";
    if (magnitude >= 0x7c00) {
        strcpy(out, magnitude > 0x7c00 ? "nan" : bits & 0x8000 ? "-inf" : "inf");
        return;
    }
    const uint64_t unit = 1u << 24;
    uint64_t value = half_units(magnitude);
    if (value % unit == 0) {
        snprintf(out, 32, "%s%llu.0", sign, value / unit);
        return;
    }
    /* Shortest decimal inside the half's rounding interval. The midpoints
     * belong to this value when its significand is even. By eight decimal
     * places the grid is finer than the smallest binary16 gap. Nonintegral
     * halves are below 2048, so even doubled scaled values fit uint64_t. */
    uint64_t low = value + half_units(magnitude - 1);
    uint64_t high = value + half_units(magnitude + 1);
    uint64_t scale = 1, decimal = 0;
    unsigned places;
    for (places = 0; places <= 8; places++, scale *= 10) {
        uint64_t scaled = value * scale;
        uint64_t floor = scaled / unit, remainder = scaled % unit;
        bool up = 2 * remainder > unit || (2 * remainder == unit && (floor & 1));
        decimal = floor + up;
        for (unsigned attempt = 0; attempt < 2; attempt++) {
            uint64_t twice = 2 * decimal * unit;
            if ((twice > low * scale && twice < high * scale) ||
                (!(magnitude & 1) && (twice == low * scale || twice == high * scale))) goto found;
            decimal = floor + !up;
        }
    }
    abort();   /* eight decimal places always separate adjacent half values */
found:
    if (value * 10000 < unit) {
        char digits[24];
        int count = snprintf(digits, sizeof digits, "%llu", decimal);
        snprintf(out, 32, "%s%c%s%se-%02u", sign, digits[0], count > 1 ? "." : "", digits + 1,
                 places + 1 - (unsigned)count);
    } else if (places) {
        snprintf(out, 32, "%s%llu.%0*llu", sign, decimal / scale, (int)places, decimal % scale);
    } else {
        snprintf(out, 32, "%s%llu.0", sign, decimal);
    }
}

typedef struct { uint64_t word[2]; } swift_string;
typedef swift_string __attribute__((swiftcall)) make_string_fn(const char *);

static void float16_description_trap(hao_thread *t, uint64_t constructor)
{
    char text[32];
    half_description(t->cpu.v[0].h[0], text);
    swift_string result = ((make_string_fn *)(uintptr_t)constructor)(text);
    t->cpu.x[0] = result.word[0];
    t->cpu.x[1] = result.word[1];
}

uint64_t hao_swift_float16_description(const char *name, void *constructor)
{
    return hao_trap_address(name, float16_description_trap, (uint64_t)(uintptr_t)constructor);
}

/*
 * LOCAL ADDITION: libswiftCore entry points that differ because the largest builtin float is FPIEEE64 on arm64 and
 * FPIEEE80 on x86_64, and a few Float16 ones (no Float16 API on x86_64). Generic code calls
 * _ExpressibleByBuiltinFloatLiteral's requirement for every literal such as 0.5, through its dispatch thunk:
 * d0 the value, x8 the result's address, x20 and x0 the type, x1 the witness table, whose first requirement it is.
 */
static void float_literal_trap(hao_thread *t, uint64_t thunk)
{
    uint64_t witness = ((const uint64_t *)(uintptr_t)t->cpu.x[1])[1];
    uint64_t own = hao_guest_of_entry(witness);                                 /* the metadata table holds a native entry to it */
    if (own) witness = own;
    if (own || hao_image_for_code(witness)) { t->cpu.pc = witness; return; }   /* a guest type's own: takes the same registers */
    double literal;
    memcpy(&literal, &t->cpu.v[0].d[0], sizeof literal);
    long double v = literal;
    register uint64_t out __asm__("rax") = t->cpu.x[8];
    register uint64_t self __asm__("r13") = t->cpu.x[20];
    register uint64_t type __asm__("rdi") = t->cpu.x[0], table __asm__("rsi") = t->cpu.x[1];
    /* swiftcc: the 80-bit value on the stack, the result's address in rax, the metatype (self) in r13 */
    __asm__ volatile("fldt %[v]\n\tmovq %%rsp, %%rbx\n\tsubq $160, %%rsp\n\tandq $-16, %%rsp\n\tfstpt (%%rsp)\n\tcallq *%[fn]\n\tmovq %%rbx, %%rsp"
                     : "+r"(out), "+r"(self), "+r"(type), "+r"(table)
                     : [v] "m"(v), [fn] "r"(thunk)
                     : "rbx", "rcx", "rdx", "r8", "r9", "r10", "r11", "memory", "cc", "st", "st(1)", "st(2)", "st(3)",
                       "st(4)", "st(5)", "st(6)", "st(7)", "xmm0", "xmm1", "xmm2", "xmm3", "xmm4", "xmm5", "xmm6", "xmm7",
                       "xmm8", "xmm9", "xmm10", "xmm11", "xmm12", "xmm13", "xmm14", "xmm15");
}

enum { HALF_EXPONENT, HALF_WIDTH, HALF_TO_DOUBLE, HALF_TO_FLOAT, HALF_BITS, HALF_INFINITY, HALF_NAN };
static void float16_trap(hao_thread *t, uint64_t which)
{
    uint32_t h = t->cpu.v[0].h[0], e = h >> 10 & 31, m = h & 0x3ff;
    int top = m ? 31 - __builtin_clz(m) : 0;                    /* the highest bit of a subnormal */
    uint64_t sign = (uint64_t)(h >> 15) << 63, bits;
    switch (which) {
    case HALF_BITS: case HALF_INFINITY: case HALF_NAN:          /* init(bitPattern:), .infinity, .nan */
        t->cpu.v[0].d[0] = which == HALF_BITS ? t->cpu.x[0] & 0xffff : which == HALF_INFINITY ? 0x7c00 : 0x7e00;
        t->cpu.v[0].d[1] = 0;
        return;
    case HALF_EXPONENT:                                         /* Int.max: infinite or NaN; Int.min: zero */
        t->cpu.x[0] = e == 31 ? INT64_MAX : e ? (uint64_t)(int64_t)((int)e - 15) : m ? (uint64_t)(int64_t)(top - 24) : (uint64_t)INT64_MIN;
        return;
    case HALF_WIDTH:
        t->cpu.x[0] = e == 31 || (!e && !m) ? (uint64_t)-1 : !m ? 0 : (uint64_t)((e ? 10 : top) - __builtin_ctz(m));
        return;
    default:
        if (e == 31) bits = sign | 0x7ffull << 52 | (uint64_t)m << 42 | (m ? 1ull << 51 : 0);
        else if (e) bits = sign | (uint64_t)(e + 1008) << 52 | (uint64_t)m << 42;
        else if (m) bits = sign | (uint64_t)(top + 999) << 52 | ((uint64_t)m << (52 - top) & 0xfffffffffffffull);
        else bits = sign;
        if (which == HALF_TO_FLOAT) {
            double d;
            memcpy(&d, &bits, sizeof d);
            float f = (float)d;
            uint32_t w;
            memcpy(&w, &f, sizeof w);
            bits = w;
        }
        t->cpu.v[0].d[0] = bits;
        t->cpu.v[0].d[1] = 0;
    }
}

/* NAME (an import from libswiftCore, HANDLE, that has no such symbol): its address here. */
bool hao_swift_core_import(void *handle, const char *name, uint64_t *addr, bool *data)
{
    static const struct { const char *name; int which; } halves[] = {
        {"_$ss7Float16V8exponentSivg", HALF_EXPONENT}, {"_$ss7Float16V16significandWidthSivg", HALF_WIDTH},
        {"_$sSdySds7Float16VcfC", HALF_TO_DOUBLE}, {"_$sSfySfs7Float16VcfC", HALF_TO_FLOAT},
        {"_$ss7Float16V10bitPatternABs6UInt16V_tcfC", HALF_BITS}, {"_$ss7Float16V8infinityABvgZ", HALF_INFINITY},
        {"_$ss7Float16V3nanABvgZ", HALF_NAN}};
    *data = false;
    if (!strcmp(name, "_$ss33_ExpressibleByBuiltinFloatLiteralP08_builtindE0xBf64__tcfCTj")) {
        void *thunk = dlsym(handle, "$ss33_ExpressibleByBuiltinFloatLiteralP08_builtindE0xBf80__tcfCTj");
        if (!thunk) return false;
        *addr = hao_trap_address(name, float_literal_trap, (uint64_t)(uintptr_t)thunk);
        return true;
    }
    /* the requirement's descriptor, in a guest conformance: the same requirement natively */
    if (!strcmp(name, "_$ss33_ExpressibleByBuiltinFloatLiteralP08_builtindE0xBf64__tcfCTq")) {
        void *requirement = dlsym(handle, "$ss33_ExpressibleByBuiltinFloatLiteralP08_builtindE0xBf80__tcfCTq");
        *addr = (uint64_t)(uintptr_t)requirement;
        return *data = requirement != NULL;
    }
    for (size_t k = 0; k < sizeof halves / sizeof *halves; k++)
        if (!strcmp(name, halves[k].name)) {
            *addr = hao_trap_address(name, float16_trap, (uint64_t)halves[k].which);
            return true;
        }
    return false;
}

/* Resolution holds the runtime loader lock. Locate the optional native Swift
 * helper beside this runtime, and let dyld apply its ordinary loading policy. */
void *hao_swift_float16_array(void)
{
    static void *helper;
    if (!helper) {
        Dl_info info;
        if (!dladdr((void *)hao_swift_float16_array, &info) || !info.dli_fname) return NULL;
        const char *slash = strrchr(info.dli_fname, '/');
        if (!slash) return NULL;
        char path[PATH_MAX];
        int n = snprintf(path, sizeof path, "%.*s/libhao_swift_compat.dylib", (int)(slash - info.dli_fname), info.dli_fname);
        if (n < 0 || (size_t)n >= sizeof path) return NULL;
        helper = dlopen(path, RTLD_NOW | RTLD_LOCAL);
    }
    return helper ? dlsym(helper, "hao_swift_float16_to_float") : NULL;
}

/* Swift.Float16's metadata once its 2-byte POD witnesses are installed and
 * read back (float16_layout); NULL before, or if that failed. */
static const void *float16_relaid;
bool hao_swift_relaid_type(const void *type)
{
    return type && __atomic_load_n(&float16_relaid, __ATOMIC_ACQUIRE) == type;
}

/* Swift.Float16 is a frozen 2-byte POD (Builtin.FPIEEE16) in the arm64 ABI
 * guest code is compiled for. x86_64 macOS libswiftCore declares it as a
 * stub with no stored field: its metadata's value witnesses are the empty
 * tuple's (size 0, stride 1), so generic code, native or guest, sized
 * and copied guest Float16 values as empty. Native x86_64 code
 * cannot use the type, so its metadata is the guest's: point it at the
 * value witnesses of a 2-byte POD (Builtin.Int16's: size and stride 2,
 * alignment 2, no extra inhabitants, as Builtin.FPIEEE16's on arm64).
 * Only a stub is changed: a struct with no fields whose witnesses have
 * size 0. Its members and conformances stay absent (docs/ISSUES.md). */
static void float16_layout(void *h)
{
    uint64_t *md = dlsym(h, "$ss7Float16VN");
    const uint64_t *pod = dlsym(h, "$sBi16_WV");
    if (!md || !pod || md[0] != 0x200 || !md[1]) return;
    const uint64_t *vwt = (const uint64_t *)(uintptr_t)md[-1];
    const uint32_t *desc = (const uint32_t *)(uintptr_t)md[1];
    /* StructDescriptor: flags, parent, name, accessor, fields, NumFields, FieldOffsetVectorOffset */
    if (!vwt || vwt[8] != 0 || desc[5] != 0) return;
    if (pod[8] != 2 || pod[9] != 2 || (uint32_t)pod[10] != 1 || pod[10] >> 32) return;
    long pg = getpagesize();
    uintptr_t lo = (uintptr_t)&md[-1] & ~(uintptr_t)(pg - 1);
    mach_vm_address_t region = lo;
    mach_vm_size_t bytes = 0;
    vm_region_basic_info_data_64_t info;
    mach_msg_type_number_t count = VM_REGION_BASIC_INFO_COUNT_64;
    mach_port_t object = MACH_PORT_NULL;
    kern_return_t kr = mach_vm_region(mach_task_self(), &region, &bytes, VM_REGION_BASIC_INFO_64, (vm_region_info_t)&info,
                                      &count, &object);
    if (object != MACH_PORT_NULL) mach_port_deallocate(mach_task_self(), object);
    int prot = PROT_READ | (kr == KERN_SUCCESS && region <= lo && (info.protection & VM_PROT_WRITE) ? PROT_WRITE : 0);
    if (kr != KERN_SUCCESS || region > lo || mprotect((void *)lo, (size_t)pg, PROT_READ | PROT_WRITE)) {
        if (hao_verbose) fprintf(stderr, "hao: Swift.Float16 metadata not writable; generic Float16 has size 0\n");
        return;
    }
    md[-1] = (uint64_t)(uintptr_t)pod;
    mprotect((void *)lo, (size_t)pg, prot);   /* as it was */
    if (*(volatile uint64_t *)&md[-1] == (uint64_t)(uintptr_t)pod) __atomic_store_n(&float16_relaid, (const void *)md, __ATOMIC_RELEASE);
    if (hao_verbose > 1) fprintf(stderr, "hao: Swift.Float16 metadata: 2-byte POD value witnesses\n");
}

/* The registration entry points are looked up only for an image that has
 * Swift metadata, and libswiftCore is opened RTLD_LOCAL: a program without
 * Swift (launchd, C tools) must not get the Swift runtime loaded, initialized
 * and visible to flat lookups. A Swift guest's own dependency on
 * libswiftCore already loads it natively. */
void hao_swift_register_image(hao_image *img)
{
    if (hao_opt.no_swiftreg) return;
    /* before the image's code runs: once libswiftCore is loaded (a Swift
     * guest's dependency on it loads it natively) */
    static int f16;
    if (!f16) {
        void *h = dlopen("/usr/lib/swift/libswiftCore.dylib", RTLD_LAZY | RTLD_LOCAL | RTLD_NOLOAD);
        if (h) {
            f16 = 1;
            float16_layout(h);
            dlclose(h);
        }
    }
    static reg_fn conf, types, protos;
    struct { const char *sect; reg_fn *fn; } tab[] = {
        {"__swift5_protos", &protos}, {"__swift5_types", &types}, {"__swift5_types2", &types}, {"__swift5_proto", &conf},
    };
    bool any = false;
    for (unsigned k = 0; k < sizeof tab / sizeof *tab && !any; k++) {
        uint64_t n;
        any = hao_image_section(img, NULL, tab[k].sect, &n) && n;
    }
    if (!any) return;
    static int init;
    if (!init) {
        init = 1;
        void *h = dlopen("/usr/lib/swift/libswiftCore.dylib", RTLD_LAZY | RTLD_LOCAL);
        if (h) {
            conf = (reg_fn)dlsym(h, "swift_registerProtocolConformances");
            types = (reg_fn)dlsym(h, "swift_registerTypeMetadataRecords");
            protos = (reg_fn)dlsym(h, "swift_registerProtocols");
        }
    }
    for (unsigned k = 0; k < sizeof tab / sizeof *tab; k++) {
        uint64_t n, a = hao_image_section(img, NULL, tab[k].sect, &n);
        if (!a || !n || !*tab[k].fn) continue;
        (*tab[k].fn)((const void *)(uintptr_t)a, (const void *)(uintptr_t)(a + n));
        if (hao_verbose > 1) fprintf(stderr, "hao: swift %s: %llu bytes registered\n", tab[k].sect, (unsigned long long)n);
    }
}
