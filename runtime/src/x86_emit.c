/* hao — x86_64 machine-code emitter. See include/hao/x86.h. */
#include "hao/x86.h"
#include <string.h>

void xb_init(xbuf *b, void *mem, size_t size)
{
    b->start = b->p = (uint8_t *)mem;
    b->end = b->start + size;
    b->overflow = false;
    b->bad = false;
    b->count = false;
    b->ren = NULL;
}
void xb_init_count(xbuf *b, const void *at, size_t size)
{
    xb_init(b, (void *)(uintptr_t)at, size);
    b->count = true;
}

void xb_u8(xbuf *b, uint8_t v)
{
    if (b->p >= b->end) { b->overflow = true; return; }
    if (!b->count) *b->p = v;
    b->p++;
}
void xb_u16(xbuf *b, uint16_t v) { xb_u8(b, (uint8_t)v); xb_u8(b, (uint8_t)(v >> 8)); }
void xb_u32(xbuf *b, uint32_t v) { xb_u16(b, (uint16_t)v); xb_u16(b, (uint16_t)(v >> 16)); }
void xb_u64(xbuf *b, uint64_t v) { xb_u32(b, (uint32_t)v); xb_u32(b, (uint32_t)(v >> 32)); }

static int fits8(int64_t v) { return v >= -128 && v <= 127; }
static int fits32(int64_t v) { return v >= INT32_MIN && v <= INT32_MAX; }

/* Contract checks: a violation sets b->bad and the caller emits nothing. */
static bool bad(xbuf *b) { b->bad = true; return false; }
static bool okreg(xbuf *b, int r) { return (r >= 0 && r < 16) || bad(b); }
static bool okmem(xbuf *b, xmem m)
{
    if (m.base != XRIP && m.base != XNONE && (m.base < 0 || m.base > 15)) return bad(b);
    if (m.index != XNONE && (m.index < 0 || m.index > 15 || m.index == RSP || m.base == XRIP)) return bad(b);
    if (m.scale != 1 && m.scale != 2 && m.scale != 4 && m.scale != 8) return bad(b);
    return true;
}
static bool oksize(xbuf *b, int size) { return size == 1 || size == 2 || size == 4 || size == 8 || bad(b); }

/* Legacy prefixes. */
enum { P_NONE = 0, P_66 = 1, P_F2 = 2, P_F3 = 4, P_LOCK = 8 };

static void prefixes(xbuf *b, int pfx)
{
    if (pfx & P_LOCK) xb_u8(b, 0xF0);
    if (pfx & P_66) xb_u8(b, 0x66);
    if (pfx & P_F2) xb_u8(b, 0xF2);
    if (pfx & P_F3) xb_u8(b, 0xF3);
}

static void rex(xbuf *b, int w, int r, int x, int bb, int force)
{
    uint8_t v = (uint8_t)(0x40 | (w ? 8 : 0) | ((r >> 3) & 1) << 2 | ((x >> 3) & 1) << 1 | ((bb >> 3) & 1));
    if (v != 0x40 || force) xb_u8(b, v);
}

static void opcodes(xbuf *b, const uint8_t *op, int n)
{
    for (int i = 0; i < n; i++) xb_u8(b, op[i]);
}

/* reg-direct form: ModRM mod=11. */
static void enc_rr(xbuf *b, int pfx, int w, int force, const uint8_t *op, int n, int reg, int rm)
{
    if (!okreg(b, reg) || !okreg(b, rm)) return;
    prefixes(b, pfx);
    rex(b, w, reg, 0, rm, force);
    opcodes(b, op, n);
    xb_u8(b, (uint8_t)(0xC0 | (reg & 7) << 3 | (rm & 7)));
}

/* memory form; an XRIP disp is emitted as given (see xmem in x86.h). */
static void enc_rm(xbuf *b, int pfx, int w, int force, const uint8_t *op, int n, int reg, xmem m)
{
    if (!okreg(b, reg) || !okmem(b, m)) return;
    int base = m.base, index = m.index;
    int bidx = (base >= 0) ? base : 0;
    int iidx = (index >= 0) ? index : 0;
    prefixes(b, pfx);
    rex(b, w, reg, iidx, bidx, force);
    opcodes(b, op, n);
    int sc = m.scale == 8 ? 3 : m.scale == 4 ? 2 : m.scale == 2 ? 1 : 0;
    if (base == XRIP) {
        xb_u8(b, (uint8_t)(0x00 | (reg & 7) << 3 | 5));
        xb_u32(b, (uint32_t)m.disp);
        return;
    }
    if (base == XNONE) {
        xb_u8(b, (uint8_t)(0x00 | (reg & 7) << 3 | 4));
        xb_u8(b, (uint8_t)(sc << 6 | ((index >= 0 ? index : 4) & 7) << 3 | 5));
        xb_u32(b, (uint32_t)m.disp);
        return;
    }
    int mod;
    if (m.disp == 0 && (base & 7) != 5) mod = 0;
    else if (fits8(m.disp)) mod = 1;
    else mod = 2;
    int need_sib = index >= 0 || (base & 7) == 4;
    if (need_sib) {
        xb_u8(b, (uint8_t)(mod << 6 | (reg & 7) << 3 | 4));
        xb_u8(b, (uint8_t)(sc << 6 | ((index >= 0 ? index : 4) & 7) << 3 | (base & 7)));
    } else {
        xb_u8(b, (uint8_t)(mod << 6 | (reg & 7) << 3 | (base & 7)));
    }
    if (mod == 1) xb_u8(b, (uint8_t)(int8_t)m.disp);
    else if (mod == 2) xb_u32(b, (uint32_t)m.disp);
}

#define OP1(x) (const uint8_t[]){x}, 1
#define OP2(x, y) (const uint8_t[]){x, y}, 2

/* ------------------------------------------------- LOCAL: renaming of xmm registers (hao/x86.h) */

static void ren_note(xbuf *b)
{
    xren *r = b->ren;
    if (r->note && xb_len(b) <= r->note_at) { xren *n = r->note; *n = *r; n->note = NULL; }
}
static void ren_kill(xren *r, int p) { r->wrote |= 1u << p; r->full[p] = r->kfull[p] = 0; r->ckind[p] = r->kkind[p] = 0; }
void xren_init(xbuf *b, xren *r, int32_t v0)
{
    xren *note = r->note;
    size_t at = r->note_at;
    memset(r, 0, sizeof *r);
    memset(r->map, -1, sizeof r->map);
    r->v0 = v0; r->note = note; r->note_at = at;
    b->ren = r;
    ren_note(b);
}
void xren_next(xbuf *b, uint32_t live)
{
    xren *r = b->ren;
    if (!r) return;
    for (int v = 0; v < 16; v++) if (!(live >> v & 1)) r->map[v] = -1;
    r->frozen = false;
    r->nlabel = r->naway = 0;
    r->back = 0;
    ren_note(b);
}
void xren_forget(xbuf *b)
{
    if (!b->ren) return;
    for (int p = 0; p < 16; p++) ren_kill(b->ren, p);
    ren_note(b);
}
void xren_trim(xbuf *b, uint32_t live)
{
    xren *r = b->ren;
    if (!r) return;
    uint32_t keep = 0;
    for (int v = 0; v < 16; v++) if ((live >> v & 1) && r->map[v] >= 0) keep |= 1u << r->map[v];
    for (int p = 0; p < 16; p++) if (!(keep >> p & 1)) ren_kill(r, p); else r->ckind[p] = r->kkind[p] = 0;
    ren_note(b);
}
void xren_place(xbuf *b, const int8_t map[16])
{
    xren *r = b->ren;
    if (!r) return;
    memcpy(r->map, map, 16);
    r->frozen = true;
    r->froze_at = xb_len(b);
    xren_forget(b);
}
/* a register no name has: rather one with nothing known, else what was known longest ago is forgotten */
static int ren_alloc(xbuf *b, uint32_t avoid)
{
    xren *r = b->ren;
    int best = -1;
    for (int v = 0; v < 16; v++) if (r->map[v] >= 0) avoid |= 1u << r->map[v];
    for (int p = 0; p < 16; p++) {
        if (avoid >> p & 1) continue;
        if (!r->full[p] && !r->ckind[p]) { best = p; break; }
        if (best < 0 || r->used[p] < r->used[best]) best = p;
    }
    if (best < 0) { bad(b); return 0; }
    ren_kill(r, best);
    r->used[best] = ++r->tick;
    ren_note(b);
    return best;
}
int xren_spare(xbuf *b, int v)
{
    if (!b->ren) return v;
    b->ren->map[v] = -1;
    return b->ren->map[v] = (int8_t)ren_alloc(b, 0);
}
static bool ren_alone(const xren *r, int v)
{
    for (int w = 0; w < 16; w++) if (w != v && r->map[w] == r->map[v]) return false;
    return true;
}
/* the register to read name v from */
static int ren_rd(xbuf *b, int v)
{
    xren *r = b->ren;
    if (!r || !okreg(b, v)) return v;
    if (r->map[v] < 0) r->map[v] = (int8_t)ren_alloc(b, 0);
    r->used[r->map[v]] = ++r->tick;
    return r->map[v];
}
int xren_at(xbuf *b, int v) { return ren_rd(b, v); }
/* the register for a new value of name v, made from register src (or -1) */
static int ren_wr(xbuf *b, int v, int src)
{
    xren *r = b->ren;
    if (!r || !okreg(b, v)) return v;
    int p = r->map[v];
    if (p >= 0 && (r->frozen || (ren_alone(r, v) && !r->full[p] && !r->ckind[p]))) ren_kill(r, p);
    else r->map[v] = (int8_t)(p = ren_alloc(b, src >= 0 ? 1u << src : 0));
    r->used[p] = ++r->tick;
    ren_note(b);
    return p;
}
static void enc_vex(xbuf *b, int map, int pp, int w, uint8_t op, int reg, int v, int rm)
{
    if (!okreg(b, reg) || !okreg(b, v) || !okreg(b, rm)) return;
    if (map == 1 && !w && rm < 8) {
        xb_u8(b, 0xC5);
        xb_u8(b, (uint8_t)((reg < 8) << 7 | (~v & 15) << 3 | pp));
    } else {
        xb_u8(b, 0xC4);
        xb_u8(b, (uint8_t)((reg < 8) << 7 | 1 << 6 | (rm < 8) << 5 | map));
        xb_u8(b, (uint8_t)((w != 0) << 7 | (~v & 15) << 3 | pp));
    }
    xb_u8(b, op);
    xb_u8(b, (uint8_t)(0xC0 | (reg & 7) << 3 | (rm & 7)));
}
static void ren_move(xbuf *b, int to, int from) { if (to != from) enc_rr(b, P_66, 0, 0, OP2(0x0F, 0x6F), to, from); }     /* movdqa */
/* before a jump: each name has a register of its own from here on */
void xren_freeze(xbuf *b)
{
    xren *r = b->ren;
    if (!r || r->frozen) return;
    for (int v = 1; v < 16; v++)
        for (int w = 0; w < v && r->map[v] >= 0; w++) if (r->map[w] == r->map[v]) {
            int q = ren_alloc(b, 0);
            ren_move(b, q, r->map[v]);
            r->map[v] = (int8_t)q;
            break;
        }
    r->frozen = true;
    r->froze_at = xb_len(b);
    memcpy(r->kfull, r->full, sizeof r->full);
    memcpy(r->kkind, r->ckind, sizeof r->ckind);
    ren_note(b);
}
/* a jump whose field is at offset `at` arrives here */
static void ren_join(xbuf *b, size_t at)
{
    xren *r = b->ren;
    if (!r) return;
    if (!r->frozen || at < r->froze_at) { xren_forget(b); return; }
    for (int p = 0; p < 16; p++) { r->full[p] &= r->kfull[p]; if (!r->kkind[p]) r->ckind[p] = 0; }
    ren_note(b);
}
static void ren_facts(xbuf *b, xren_facts *f, bool constants)
{
    xren *r = b->ren;
    f->at = xb_len(b);
    for (int p = 0; p < 16; p++) {
        f->full[p] = r->full[p] & -r->full[p];                    /* one: the others may change on the way */
        f->ckind[p] = constants && !f->full[p] ? r->ckind[p] : 0;
        f->cval[p] = r->cval[p];
    }
}
/* make f true again; at most `most` registers, those used last. Changes rax if f has constants, never EFLAGS */
static void ren_restore(xbuf *b, xren_facts *f, int most, uint32_t skip)
{
    xren *r = b->ren;
    uint32_t todo = 0;
    for (int p = 0; p < 16; p++) {
        if ((skip >> p & 1) && (f->full[p] || f->ckind[p])) f->full[p] = 0, f->ckind[p] = 0;
        if (f->full[p] ? !(r->full[p] & f->full[p]) : f->ckind[p] && !(r->ckind[p] == f->ckind[p] && r->cval[p] == f->cval[p])) todo |= 1u << p;
    }
    while (__builtin_popcount(todo) > most) {
        int old = -1;
        for (int p = 0; p < 16; p++) if ((todo >> p & 1) && (old < 0 || r->used[p] < r->used[old])) old = p;
        todo &= ~(1u << old);
        f->full[old] = 0; f->ckind[old] = 0;
    }
    for (int p = 0; p < 16; p++) if (todo >> p & 1) {
        ren_kill(r, p);
        if (f->full[p]) {
            enc_rm(b, P_F3, 0, 0, OP2(0x0F, 0x6F), p, xm(RBX, r->v0 + 16 * __builtin_ctz(f->full[p])));
            r->full[p] = f->full[p];
        } else {
            x_mov_ri(b, RAX, f->cval[p]);
            enc_rr(b, P_66, 1, 0, OP2(0x0F, 0x6E), p, RAX);
            if (f->ckind[p] == 2) enc_rr(b, P_66, 0, 0, OP2(0x0F, 0x6C), p, p);
            r->ckind[p] = f->ckind[p]; r->cval[p] = f->cval[p];
        }
        ren_note(b);
    }
}
size_t x_label(xbuf *b, bool constants)
{
    xren *r = b->ren;
    if (r) {
        xren_freeze(b);
        if (r->nlabel == 4) { bad(b); return xb_len(b); }
        xren_facts *f = &r->label[r->nlabel++];
        ren_facts(b, f, constants);
        if (!constants) for (int v = 0; v < 16; v++) if (r->map[v] >= 0) f->full[r->map[v]] = 0;     /* a loop goes on computing in it */
        memcpy(r->full, f->full, sizeof r->full);
        memcpy(r->ckind, f->ckind, sizeof r->ckind);
        ren_note(b);
    }
    return xb_len(b);
}
static xren_facts *ren_label(xren *r, size_t target)
{
    for (int k = 0; k < r->nlabel; k++) if (r->label[k].at == target) return &r->label[k];
    return NULL;
}
void x_back(xbuf *b, size_t label)
{
    if (!b->ren) return;
    xren_facts *f = ren_label(b->ren, label), g;
    if (!f) { bad(b); return; }
    g = *f;
    ren_restore(b, &g, 16, 0);
    b->ren->back = label + 1;
}
/* only right behind x_back */
static bool ren_backward(xbuf *b, size_t target)
{
    xren *r = b->ren;
    if (!r) return true;
    bool ok = r->back == target + 1;
    r->back = 0;
    return ok || bad(b);
}
/* A jmp whose field is at `at` arrives here, behind code that made a call: what was known at the jmp is made true here too, and the
 * jmp then goes behind that. The new place, or 0: not one of these. */
static size_t ren_rejoin(xbuf *b, size_t at)
{
    xren *r = b->ren;
    if (!r || !r->called || !r->frozen) return 0;
    for (int k = 0; k < r->naway; k++) if (r->away[k].at == at) {
        xren_facts *f = &r->away[k];
        ren_restore(b, f, 8, r->wrote);
        memcpy(r->full, f->full, sizeof r->full);
        memcpy(r->ckind, f->ckind, sizeof r->ckind);
        memcpy(r->cval, f->cval, sizeof r->cval);
        memset(r->kfull, 0, sizeof r->kfull);
        memset(r->kkind, 0, sizeof r->kkind);
        ren_note(b);
        return xb_len(b);
    }
    return 0;
}
static void ren_call(xbuf *b)
{
    xren_forget(b);
    if (b->ren) { b->ren->called = true; b->ren->wrote = 0; }
}
/* the number of the V register m is all of, or -1 */
static int ren_vreg(const xbuf *b, xmem m)
{
    int32_t off = m.disp - (b->ren ? b->ren->v0 : 0);
    return b->ren && m.base == RBX && m.index == XNONE && off >= 0 && off < 512 && !(off & 15) ? off >> 4 : -1;
}
/* size bytes at m were written */
static void ren_stored(xbuf *b, xmem m, int size)
{
    xren *r = b->ren;
    if (!r || m.base != RBX) return;
    if (m.index != XNONE) { xren_forget(b); return; }
    int32_t off = m.disp - r->v0;
    if (off + size <= 0 || off >= 512) return;
    uint32_t gone = (off >= 0 ? 1u << (off >> 4) : 0) | (off + size - 1 < 512 ? 1u << ((off + size - 1) >> 4) : 0);
    for (int p = 0; p < 16; p++) { r->full[p] &= ~gone; r->kfull[p] &= ~gone; }
    ren_note(b);
}
static int ren_find(const xren *r, int vreg)
{
    if (vreg >= 0) for (int p = 0; p < 16; p++) if (r->full[p] >> vreg & 1) return p;
    return -1;
}
/* name v = register p, which stays as it is */
static void ren_same(xbuf *b, int v, int p)
{
    xren *r = b->ren;
    if (!okreg(b, v)) return;
    r->used[p] = ++r->tick;
    if (!r->frozen) r->map[v] = (int8_t)p;
    else if (r->map[v] != p) ren_move(b, ren_wr(b, v, p), p);
    ren_note(b);
}
bool xren_const(xbuf *b, int x, uint64_t v, bool both)
{
    xren *r = b->ren;
    if (r) for (int p = 0; p < 16; p++) if (r->ckind[p] == 1 + both && r->cval[p] == v) { ren_same(b, x, p); return true; }
    return false;
}
void xren_is_const(xbuf *b, int x, uint64_t v, bool both)
{
    xren *r = b->ren;
    if (!r) return;
    int p = ren_rd(b, x);
    r->ckind[p] = (uint8_t)(1 + both); r->kkind[p] = 0; r->cval[p] = v;
}

/* What an operation does with its operands (ModRM reg, r/m) */
enum { K_RW, K_FULL, K_COPY, K_READ, K_TO_GPR, K_XMM_TO_GPR, K_GPR_FULL, K_GPR_RW, K_BAD };
static int sse_kind(int pfx, uint8_t op)
{
    const bool scalar = pfx == P_F2 || pfx == P_F3;
    switch (op) {
    case 0x6F: case 0x28: return K_COPY;
    case 0x10: return scalar ? K_RW : K_COPY;
    case 0x12: case 0x16: return scalar ? K_FULL : K_RW;
    case 0x5A: case 0x51: case 0x52: case 0x53: return scalar ? K_RW : K_FULL;
    case 0x7E: return pfx == P_F3 ? K_FULL : K_XMM_TO_GPR;
    case 0x6E: return K_GPR_FULL;
    case 0x2A: case 0xC4: return K_GPR_RW;
    case 0xD7: case 0x50: case 0x2C: case 0x2D: case 0xC5: return K_TO_GPR;
    case 0x2E: case 0x2F: return K_READ;
    case 0x70: case 0x5B: case 0xE6: return K_FULL;
    case 0x11: case 0x13: case 0x17: case 0x29: case 0x2B: case 0x7F: case 0xD6: case 0xE7: case 0xF7: return K_BAD;
    default: return K_RW;
    }
}
static bool sse_makes_constant(uint8_t op)      /* of twice the same operand, whatever it is */
{
    return op == 0xEF || op == 0x57 || (op >= 0x74 && op <= 0x76) || (op >= 0xF8 && op <= 0xFB) || (op >= 0x64 && op <= 0x66) || op == 0xDF;
}
static int vex_pp(int pfx) { return pfx == P_66 ? 1 : pfx == P_F3 ? 2 : pfx == P_F2 ? 3 : 0; }
/* map 1, 2, 3: 0F, 0F38, 0F3A. imm: -1, or the byte that follows */
static void enc_sse(xbuf *b, int map, int kind, int pfx, int w, uint8_t op, int reg, int rm, int imm)
{
    const uint8_t ops[3] = {0x0F, map == 1 ? op : map == 2 ? 0x38 : 0x3A, op};
    const int nops = map == 1 ? 2 : 3;
    uint8_t *start = b->p;
    if (!okreg(b, reg) || !okreg(b, rm)) return;
    if (b->ren) {
        xren *r = b->ren;
        switch (kind) {
        case K_COPY: ren_same(b, reg, ren_rd(b, rm)); return;
        case K_FULL: rm = ren_rd(b, rm); reg = ren_wr(b, reg, rm); break;
        case K_READ: reg = ren_rd(b, reg); rm = ren_rd(b, rm); break;
        case K_TO_GPR: rm = ren_rd(b, rm); break;
        case K_XMM_TO_GPR: reg = ren_rd(b, reg); break;
        case K_GPR_FULL: reg = ren_wr(b, reg, -1); break;
        case K_BAD: bad(b); return;
        default:
            if (kind == K_RW && rm == reg && map == 1 && imm < 0 && sse_makes_constant(op)) { rm = reg = ren_wr(b, reg, -1); break; }
            if (kind == K_RW) rm = ren_rd(b, rm);
            int p = ren_rd(b, reg);
            if (r->frozen || (ren_alone(r, reg) && !r->full[p] && !r->ckind[p])) { ren_kill(r, p); ren_note(b); reg = p; break; }
            int q = ren_alloc(b, 1u << p | (kind == K_RW ? 1u << rm : 0));
            r->map[reg] = (int8_t)q;
            enc_vex(b, map, vex_pp(pfx), w, op, q, p, rm);
            if (imm >= 0) xb_u8(b, (uint8_t)imm);
            return;
        }
    }
    enc_rr(b, pfx, w, 0, ops, nops, reg, rm);
    if (imm >= 0 && b->p != start) xb_u8(b, (uint8_t)imm);
}
/* a load of all of name x, or a store from it */
static void enc_load(xbuf *b, int pfx, uint8_t op, int x, xmem m, bool all)
{
    if (b->ren) {
        int v = ren_vreg(b, m), p = ren_find(b->ren, v);
        if (all && p >= 0) { ren_same(b, x, p); return; }
        if (p >= 0 && pfx == P_F3 && op == 0x7E) { enc_rr(b, P_F3, 0, 0, OP2(0x0F, 0x7E), ren_wr(b, x, p), p); return; }     /* its low half */
        if (p >= 0 && pfx == P_66 && op == 0x6E) {               /* vinsertps: its low word, zero above */
            enc_vex(b, 3, 1, 0, 0x21, ren_wr(b, x, p), p, p);
            xb_u8(b, 0x0E);
            return;
        }
        int q = ren_wr(b, x, -1);
        enc_rm(b, pfx, 0, 0, OP2(0x0F, op), q, m);
        if (all && v >= 0) { b->ren->full[q] = 1u << v; ren_note(b); }
        return;
    }
    enc_rm(b, pfx, 0, 0, OP2(0x0F, op), x, m);
}
static void enc_store(xbuf *b, int pfx, uint8_t op, xmem m, int x, int size)
{
    int p = ren_rd(b, x), v = ren_vreg(b, m);
    enc_rm(b, pfx, 0, 0, OP2(0x0F, op), p, m);
    ren_stored(b, m, size);
    if (size == 16 && v >= 0) { b->ren->full[p] |= 1u << v; ren_note(b); }
}

/* ---------------------------------------------------------------- moves */

void x_mov_rr(xbuf *b, int w, int dst, int src)
{
    enc_rr(b, 0, w, 0, OP1(0x89), src, dst);
}

void x_mov_ri(xbuf *b, int dst, uint64_t imm)
{
    if (!okreg(b, dst)) return;
    if (imm <= 0xFFFFFFFFull) {
        rex(b, 0, 0, 0, dst, 0);
        xb_u8(b, (uint8_t)(0xB8 + (dst & 7)));
        xb_u32(b, (uint32_t)imm);
    } else if ((int64_t)imm >= INT32_MIN && (int64_t)imm <= INT32_MAX) {
        enc_rr(b, 0, 1, 0, OP1(0xC7), 0, dst);
        xb_u32(b, (uint32_t)imm);
    } else {
        rex(b, 1, 0, 0, dst, 0);
        xb_u8(b, (uint8_t)(0xB8 + (dst & 7)));
        xb_u64(b, imm);
    }
}

void x_mov_ld(xbuf *b, int size, int dst, xmem m)
{
    switch (size) {
    case 1: enc_rm(b, 0, 0, 0, OP2(0x0F, 0xB6), dst, m); break;
    case 2: enc_rm(b, 0, 0, 0, OP2(0x0F, 0xB7), dst, m); break;
    case 4: enc_rm(b, 0, 0, 0, OP1(0x8B), dst, m); break;
    case 8: enc_rm(b, 0, 1, 0, OP1(0x8B), dst, m); break;
    default: bad(b); break;
    }
}

void x_movs_ld(xbuf *b, int size, int w, int dst, xmem m)
{
    switch (size) {
    case 1: enc_rm(b, 0, w, 0, OP2(0x0F, 0xBE), dst, m); break;
    case 2: enc_rm(b, 0, w, 0, OP2(0x0F, 0xBF), dst, m); break;
    case 4: if (w) enc_rm(b, 0, 1, 0, OP1(0x63), dst, m); else enc_rm(b, 0, 0, 0, OP1(0x8B), dst, m); break;
    default: bad(b); break;
    }
}

void x_mov_st(xbuf *b, int size, xmem m, int src)
{
    switch (size) {
    case 1: enc_rm(b, 0, 0, src >= 4, OP1(0x88), src, m); break;
    case 2: enc_rm(b, P_66, 0, 0, OP1(0x89), src, m); break;
    case 4: enc_rm(b, 0, 0, 0, OP1(0x89), src, m); break;
    case 8: enc_rm(b, 0, 1, 0, OP1(0x89), src, m); break;
    default: bad(b); break;
    }
    ren_stored(b, m, size);
}

void x_mov_mi(xbuf *b, int size, xmem m, int32_t imm)
{
    if (!oksize(b, size)) return;
    ren_stored(b, m, size);
    if (size == 1) { enc_rm(b, 0, 0, 0, OP1(0xC6), 0, m); xb_u8(b, (uint8_t)imm); return; }
    if (size == 2) { enc_rm(b, P_66, 0, 0, OP1(0xC7), 0, m); xb_u16(b, (uint16_t)imm); return; }
    enc_rm(b, 0, size == 8, 0, OP1(0xC7), 0, m);
    xb_u32(b, (uint32_t)imm);
}

void x_lea(xbuf *b, int w, int dst, xmem m) { enc_rm(b, 0, w, 0, OP1(0x8D), dst, m); }

/* Patch the disp32 that ends the instruction just emitted (it started at
 * `start`) so that it addresses `target`. */
static void rip_fix(xbuf *b, uint8_t *start, const void *target)
{
    if (b->overflow || b->p == start) return;   /* nothing (complete) was emitted */
    int64_t d = (int64_t)(intptr_t)target - (int64_t)(intptr_t)b->p;
    if (!fits32(d)) { b->p = start; bad(b); return; }
    int32_t v = (int32_t)d;
    if (!b->count) memcpy(b->p - 4, &v, 4);
}
void x_mov_ld_rip(xbuf *b, int size, int dst, const void *target)
{
    uint8_t *start = b->p;
    x_mov_ld(b, size, dst, xm(XRIP, 0));
    rip_fix(b, start, target);
}
void x_lea_rip(xbuf *b, int dst, const void *target)
{
    uint8_t *start = b->p;
    x_lea(b, 1, dst, xm(XRIP, 0));
    rip_fix(b, start, target);
}
void x_movzx8_rr(xbuf *b, int dst, int src) { enc_rr(b, 0, 0, src >= 4, OP2(0x0F, 0xB6), dst, src); }
void x_movzx16_rr(xbuf *b, int dst, int src) { enc_rr(b, 0, 0, 0, OP2(0x0F, 0xB7), dst, src); }

void x_movsx_rr(xbuf *b, int srcsize, int w, int dst, int src)
{
    if (srcsize == 1) enc_rr(b, 0, w, src >= 4, OP2(0x0F, 0xBE), dst, src);
    else if (srcsize == 2) enc_rr(b, 0, w, 0, OP2(0x0F, 0xBF), dst, src);
    else enc_rr(b, 0, 1, 0, OP1(0x63), dst, src);
}

/* ------------------------------------------------------------------ ALU */

void x_alu_rr(xbuf *b, int op, int w, int dst, int src)
{
    enc_rr(b, 0, w, 0, OP1((uint8_t)(op << 3 | 1)), src, dst);
}
void x_alu_rm(xbuf *b, int op, int w, int dst, xmem m)
{
    enc_rm(b, 0, w, 0, OP1((uint8_t)(op << 3 | 3)), dst, m);
}
void x_alu_mr(xbuf *b, int op, int w, xmem m, int src)
{
    enc_rm(b, 0, w, 0, OP1((uint8_t)(op << 3 | 1)), src, m);
    ren_stored(b, m, 8);
}
void x_alu_ri(xbuf *b, int op, int w, int dst, int32_t imm)
{
    if (fits8(imm)) { enc_rr(b, 0, w, 0, OP1(0x83), op, dst); xb_u8(b, (uint8_t)imm); }
    else { enc_rr(b, 0, w, 0, OP1(0x81), op, dst); xb_u32(b, (uint32_t)imm); }
}
void x_alu_mi(xbuf *b, int op, int w, xmem m, int32_t imm)
{
    ren_stored(b, m, 8);
    if (fits8(imm)) { enc_rm(b, 0, w, 0, OP1(0x83), op, m); xb_u8(b, (uint8_t)imm); }
    else { enc_rm(b, 0, w, 0, OP1(0x81), op, m); xb_u32(b, (uint32_t)imm); }
}
void x_test_rr(xbuf *b, int w, int a, int c) { enc_rr(b, 0, w, 0, OP1(0x85), c, a); }
void x_test_ri(xbuf *b, int w, int r, int32_t imm)
{
    enc_rr(b, 0, w, 0, OP1(0xF7), 0, r);
    xb_u32(b, (uint32_t)imm);
}
void x_test_mi8(xbuf *b, xmem m, uint8_t imm)
{
    enc_rm(b, 0, 0, 0, OP1(0xF6), 0, m);
    xb_u8(b, imm);
}
void x_shift_ri(xbuf *b, int op, int w, int r, uint8_t imm)
{
    if (imm == 1) { enc_rr(b, 0, w, 0, OP1(0xD1), op, r); return; }
    enc_rr(b, 0, w, 0, OP1(0xC1), op, r);
    xb_u8(b, imm);
}
void x_shift_cl(xbuf *b, int op, int w, int r) { enc_rr(b, 0, w, 0, OP1(0xD3), op, r); }
void x_unary(xbuf *b, int op, int w, int r) { enc_rr(b, 0, w, 0, OP1(0xF7), op, r); }
void x_imul_rr(xbuf *b, int w, int dst, int src) { enc_rr(b, 0, w, 0, OP2(0x0F, 0xAF), dst, src); }
void x_bsr(xbuf *b, int w, int dst, int src) { enc_rr(b, 0, w, 0, OP2(0x0F, 0xBD), dst, src); }
void x_bsf(xbuf *b, int w, int dst, int src) { enc_rr(b, 0, w, 0, OP2(0x0F, 0xBC), dst, src); }
void x_crc32(xbuf *b, int size, int dst, int src)
{
    if (size != 1 && size != 2 && size != 4 && size != 8) { bad(b); return; }
    /* F2 (66 for a word source) [REX] 0F 38 F0 (byte source) / F1 */
    enc_rr(b, P_F2 | (size == 2 ? P_66 : 0), size == 8, size == 1 && src >= 4 && src < 8,
           (const uint8_t[]){0x0F, 0x38, (uint8_t)(size == 1 ? 0xF0 : 0xF1)}, 3, dst, src);
}
void x_bswap(xbuf *b, int w, int r)
{
    if (!okreg(b, r)) return;
    rex(b, w, 0, 0, r, 0);
    xb_u8(b, 0x0F);
    xb_u8(b, (uint8_t)(0xC8 + (r & 7)));
}
static bool okcc(xbuf *b, int cc) { return (cc >= 0 && cc < 16) || bad(b); }
void x_cmov_rr(xbuf *b, int cc, int w, int dst, int src)
{
    if (!okcc(b, cc)) return;
    enc_rr(b, 0, w, 0, OP2(0x0F, (uint8_t)(0x40 | cc)), dst, src);
}
void x_cmov_rm(xbuf *b, int cc, int w, int dst, xmem m)
{
    if (!okcc(b, cc)) return;
    enc_rm(b, 0, w, 0, OP2(0x0F, (uint8_t)(0x40 | cc)), dst, m);
}
void x_setcc(xbuf *b, int cc, int r) { if (!okcc(b, cc)) return; enc_rr(b, 0, 0, r >= 4, OP2(0x0F, (uint8_t)(0x90 | cc)), 0, r); }
void x_cqo(xbuf *b, int w) { if (w) xb_u8(b, 0x48); xb_u8(b, 0x99); }
void x_xchg_rr(xbuf *b, int w, int a, int c) { enc_rr(b, 0, w, 0, OP1(0x87), c, a); }

/* --------------------------------------------------------- control flow */

size_t x_jcc32(xbuf *b, int cc)
{
    if (!okcc(b, cc)) cc = XCC_O;
    xren_freeze(b);
    xb_u8(b, 0x0F); xb_u8(b, (uint8_t)(0x80 | cc));
    size_t at = xb_len(b);
    xb_u32(b, 0);
    return at;
}
size_t x_jmp32(xbuf *b)
{
    xren_freeze(b);
    xb_u8(b, 0xE9);
    size_t at = xb_len(b);
    if (b->ren && b->ren->naway < 3) {
        ren_facts(b, &b->ren->away[b->ren->naway++], true);
        b->ren->called = false;
    }
    xb_u32(b, 0);
    return at;
}
size_t x_jcc8(xbuf *b, int cc)
{
    if (!okcc(b, cc)) cc = XCC_O;
    xren_freeze(b);
    xb_u8(b, (uint8_t)(0x70 | cc));
    size_t at = xb_len(b);
    xb_u8(b, 0);
    return at;
}
size_t x_jmp8(xbuf *b)
{
    xren_freeze(b);
    xb_u8(b, 0xEB);
    size_t at = xb_len(b);
    xb_u8(b, 0);
    return at;
}
bool x_patch32(xbuf *b, size_t at, size_t target)
{
    size_t behind = b->ren && target == xb_len(b) ? ren_rejoin(b, at) : 0;
    if (behind) target = behind;
    int64_t rel = (int64_t)target - (int64_t)(at + 4);
    if (at + 4 > xb_len(b) || !fits32(rel)) return bad(b);
    if (behind) ; else if (target == xb_len(b)) ren_join(b, at); else if (target <= at && !ren_backward(b, target)) return false;
    int32_t v = (int32_t)rel;
    if (!b->count) memcpy(b->start + at, &v, 4);
    return true;
}
bool x_patch8(xbuf *b, size_t at, size_t target)
{
    int64_t rel = (int64_t)target - (int64_t)(at + 1);
    if (at + 1 > xb_len(b) || !fits8(rel)) return bad(b);
    if (target == xb_len(b)) ren_join(b, at); else if (target <= at && !ren_backward(b, target)) return false;
    if (!b->count) b->start[at] = (uint8_t)(int8_t)rel;
    return true;
}
void x_call_r(xbuf *b, int r) { enc_rr(b, 0, 0, 0, OP1(0xFF), 2, r); ren_call(b); }
void x_call_m(xbuf *b, xmem m) { enc_rm(b, 0, 0, 0, OP1(0xFF), 2, m); ren_call(b); }
void x_jmp_r(xbuf *b, int r) { enc_rr(b, 0, 0, 0, OP1(0xFF), 4, r); }
void x_jmp_m(xbuf *b, xmem m) { enc_rm(b, 0, 0, 0, OP1(0xFF), 4, m); }
void x_ret(xbuf *b) { xb_u8(b, 0xC3); }
void x_push_r(xbuf *b, int r) { if (!okreg(b, r)) return; rex(b, 0, 0, 0, r, 0); xb_u8(b, (uint8_t)(0x50 + (r & 7))); }
void x_pop_r(xbuf *b, int r) { if (!okreg(b, r)) return; rex(b, 0, 0, 0, r, 0); xb_u8(b, (uint8_t)(0x58 + (r & 7))); }
void x_push_m(xbuf *b, xmem m) { enc_rm(b, 0, 0, 0, OP1(0xFF), 6, m); }
void x_pop_m(xbuf *b, xmem m) { enc_rm(b, 0, 0, 0, OP1(0x8F), 0, m); ren_stored(b, m, 8); }
void x_push_i32(xbuf *b, int32_t imm) { xb_u8(b, 0x68); xb_u32(b, (uint32_t)imm); }
void x_pushfq(xbuf *b) { xb_u8(b, 0x9C); }
void x_popfq(xbuf *b) { xb_u8(b, 0x9D); }
void x_lahf(xbuf *b) { xb_u8(b, 0x9F); }
void x_sahf(xbuf *b) { xb_u8(b, 0x9E); }
void x_add_al_i8(xbuf *b, uint8_t imm) { xb_u8(b, 0x04); xb_u8(b, imm); }
void x_cmc(xbuf *b) { xb_u8(b, 0xF5); }
void x_stc(xbuf *b) { xb_u8(b, 0xF9); }
void x_clc(xbuf *b) { xb_u8(b, 0xF8); }
void x_syscall(xbuf *b) { xb_u8(b, 0x0F); xb_u8(b, 0x05); }
void x_ud2(xbuf *b) { xb_u8(b, 0x0F); xb_u8(b, 0x0B); }
void x_int3(xbuf *b) { xb_u8(b, 0xCC); }
void x_nop(xbuf *b) { xb_u8(b, 0x90); }
void x_nopn(xbuf *b, int n)
{
    if (n < 0 || n > 3) { bad(b); return; }
    if (n == 1) xb_u8(b, 0x90);                                          /* nop */
    else if (n == 2) { xb_u8(b, 0x66); xb_u8(b, 0x90); }                /* xchg ax, ax */
    else if (n == 3) { xb_u8(b, 0x0F); xb_u8(b, 0x1F); xb_u8(b, 0x00); } /* nop dword [rax] */
}

/* -------------------------------------------------------------- atomics */

void x_lock_cmpxchg(xbuf *b, int size, xmem m, int src)
{
    if (!oksize(b, size)) return;
    int pfx = P_LOCK | (size == 2 ? P_66 : 0);
    ren_stored(b, m, size);
    enc_rm(b, pfx, size == 8, size == 1 && src >= 4, OP2(0x0F, (uint8_t)(size == 1 ? 0xB0 : 0xB1)), src, m);
}
void x_lock_xadd(xbuf *b, int size, xmem m, int src)
{
    if (!oksize(b, size)) return;
    int pfx = P_LOCK | (size == 2 ? P_66 : 0);
    ren_stored(b, m, size);
    enc_rm(b, pfx, size == 8, size == 1 && src >= 4, OP2(0x0F, (uint8_t)(size == 1 ? 0xC0 : 0xC1)), src, m);
}

/* ------------------------------------------------------------------ SSE */

void x_movdqu_ld(xbuf *b, int x, xmem m) { enc_load(b, P_F3, 0x6F, x, m, true); }
void x_movdqu_st(xbuf *b, xmem m, int x) { enc_store(b, P_F3, 0x7F, m, x, 16); }
void x_movq_ld(xbuf *b, int x, xmem m) { enc_load(b, P_F3, 0x7E, x, m, false); }
void x_movd_ld(xbuf *b, int x, xmem m) { enc_load(b, P_66, 0x6E, x, m, false); }
void x_movq_st(xbuf *b, xmem m, int x) { enc_store(b, P_66, 0xD6, m, x, 8); }
void x_movd_st(xbuf *b, xmem m, int x) { enc_store(b, P_66, 0x7E, m, x, 4); }
void x_movdqa_ld(xbuf *b, int x, xmem m) { enc_load(b, P_66, 0x6F, x, m, true); }
void x_movdqa_st(xbuf *b, xmem m, int x) { enc_store(b, P_66, 0x7F, m, x, 16); }

size_t x_jrcxz8(xbuf *b)
{
    xren_freeze(b);
    xb_u8(b, 0xE3);
    size_t at = xb_len(b);
    xb_u8(b, 0);
    return at;
}
void x_mfence(xbuf *b) { xb_u8(b, 0x0F); xb_u8(b, 0xAE); xb_u8(b, 0xF0); }
void x_stmxcsr(xbuf *b, xmem m) { enc_rm(b, P_NONE, 0, 0, OP2(0x0F, 0xAE), 3, m); ren_stored(b, m, 4); }
void x_ldmxcsr(xbuf *b, xmem m) { enc_rm(b, P_NONE, 0, 0, OP2(0x0F, 0xAE), 2, m); }
void x_vzeroupper(xbuf *b) { xb_u8(b, 0xC5); xb_u8(b, 0xF8); xb_u8(b, 0x77); }
void x_xchg_mr(xbuf *b, int size, xmem m, int r)
{
    if (!oksize(b, size)) return;
    ren_stored(b, m, size);
    enc_rm(b, size == 2 ? P_66 : 0, size == 8, size == 1 && r >= 4, OP1((uint8_t)(size == 1 ? 0x86 : 0x87)), r, m);
}
void x_shrd_ri(xbuf *b, int w, int dst, int src, uint8_t imm)
{
    enc_rr(b, 0, w, 0, OP2(0x0F, 0xAC), src, dst);
    xb_u8(b, imm);
}

static int sse_pfx(xbuf *b, int pfx)
{
    switch (pfx) {
    case 0: return P_NONE;
    case 0x66: return P_66;
    case 0xF2: return P_F2;
    case 0xF3: return P_F3;
    default: bad(b); return -1;
    }
}
void x_sse_rr(xbuf *b, int pfx, uint8_t op, int w, int dst, int src)
{
    int p = sse_pfx(b, pfx);
    if (p >= 0) enc_sse(b, 1, sse_kind(p, op), p, w, op, dst, src, -1);
}
void x_psllq_ri(xbuf *b, int x, uint8_t imm) { x_sse_shift_ri(b, 0x73, 6, x, imm); }
void x_sse_rri(xbuf *b, int pfx, uint8_t op, int dst, int src, uint8_t imm)
{
    int p = sse_pfx(b, pfx);
    if (p >= 0) enc_sse(b, 1, sse_kind(p, op), p, 0, op, dst, src, imm);
}
void x_sse_shift_ri(xbuf *b, uint8_t op, int digit, int x, uint8_t imm)
{
    if (op < 0x71 || op > 0x73 || (op == 0x73 ? (digit != 2 && digit != 3 && digit != 6 && digit != 7) : (digit != 2 && digit != 4 && digit != 6))) { bad(b); return; }
    if (!okreg(b, x)) return;
    if (b->ren) {
        int p = ren_rd(b, x), q = ren_wr(b, x, p);
        if (p != q) { enc_vex(b, 1, 1, 0, op, digit, q, p); xb_u8(b, imm); return; }     /* the new register is VEX.vvvv */
        x = p;
    }
    uint8_t *start = b->p;
    enc_rr(b, P_66, 0, 0, OP2(0x0F, op), digit, x);
    if (b->p != start) xb_u8(b, imm);
}
void x_sse_rm(xbuf *b, int pfx, uint8_t op, int w, int reg, xmem m)
{
    int p = sse_pfx(b, pfx);
    if (p < 0) return;
    if (op == 0x11 || op == 0x29 || op == 0x7F) { enc_store(b, p, op, m, reg, p == P_F2 ? 8 : p == P_F3 && op == 0x11 ? 4 : 16); return; }
    if (b->ren) switch (sse_kind(p, op)) {
    case K_COPY: enc_load(b, p, op, reg, m, true); return;
    case K_FULL: case K_GPR_FULL: reg = ren_wr(b, reg, -1); break;
    case K_READ: reg = ren_rd(b, reg); break;
    case K_TO_GPR: break;
    case K_RW: case K_GPR_RW:
        if (op == 0x10) { reg = ren_wr(b, reg, -1); break; }       /* movss, movsd: zero above */
        int from = ren_rd(b, reg), to = ren_wr(b, reg, from);
        ren_move(b, to, from);
        reg = to;
        break;
    default: bad(b); return;
    }
    enc_rm(b, p, w, 0, OP2(0x0F, op), reg, m);
}
void x_sse38_rr(xbuf *b, uint8_t op, int dst, int src)
{
    const bool full = (op >= 0x1C && op <= 0x1E) || (op >= 0x20 && op <= 0x25) || (op >= 0x30 && op <= 0x35) || op == 0x41 || op == 0xDB;
    enc_sse(b, 2, full ? K_FULL : op == 0x17 ? K_READ : op == 0x10 || op == 0x14 || op == 0x15 ? K_BAD : K_RW, P_66, 0, op, dst, src, -1);
}
void x_pextrq(xbuf *b, int r, int xmm) { enc_sse(b, 3, K_XMM_TO_GPR, P_66, 1, 0x16, xmm, r, 1); }
void x_pinsrq(xbuf *b, int xmm, int r) { enc_sse(b, 3, K_GPR_RW, P_66, 1, 0x22, xmm, r, 1); }
void x_sse3a_rri(xbuf *b, uint8_t op, int dst, int src, uint8_t imm)
{
    enc_sse(b, 3, op == 0x08 || op == 0x09 || op == 0xDF ? K_FULL : K_RW, P_66, 0, op, dst, src, imm);
}

void x_fnstcw(xbuf *b, xmem m) { enc_rm(b, P_NONE, 0, 0, OP1(0xD9), 7, m); }
void x_fldcw(xbuf *b, xmem m) { enc_rm(b, P_NONE, 0, 0, OP1(0xD9), 5, m); }
void x_fnstsw(xbuf *b, xmem m) { enc_rm(b, P_NONE, 0, 0, OP1(0xDD), 7, m); }
void x_fnclex(xbuf *b) { xb_u8(b, 0xDB); xb_u8(b, 0xE2); }

/* LOCAL: see hao/x86.h */
static void vex3(xbuf *b, int map, int pp, int w, uint8_t op, int dst, int a, int s)
{
    if (b->ren && okreg(b, dst) && okreg(b, a) && okreg(b, s)) {
        a = ren_rd(b, a); s = ren_rd(b, s);
        xren *r = b->ren;
        int p = r->map[dst];
        if (p == a || p == s || p < 0) {                          /* in place only if nothing else is lost */
            if (p < 0 || (!r->frozen && (!ren_alone(r, dst) || r->full[p] || r->ckind[p]))) r->map[dst] = (int8_t)(p = ren_alloc(b, 1u << a | 1u << s));
            else ren_kill(r, p);
        } else { p = ren_wr(b, dst, a); if (p == s) { bad(b); return; } }
        r->used[p] = ++r->tick;
        ren_note(b);
        dst = p;
    }
    enc_vex(b, map, pp, w, op, dst, a, s);
}
void x_vex_rrr(xbuf *b, int pp, uint8_t op, int dst, int a, int s)
{
    if (pp & ~3) { bad(b); return; }
    vex3(b, 1, pp, 0, op, dst, a, s);
}
void x_vex_rrm(xbuf *b, int pp, uint8_t op, int dst, int a, xmem m)      /* m: base and offset, the base below 8; map 1 */
{
    if ((pp & ~3) || !okreg(b, dst) || !okreg(b, a) || m.base < 0 || m.base > 7 || m.base == 4 || m.index >= 0) { bad(b); return; }
    if (b->ren) {
        a = ren_rd(b, a);
        xren *r = b->ren;
        int p = r->map[dst];
        if (p == a || p < 0) {
            if (p < 0 || (!r->frozen && (!ren_alone(r, dst) || r->full[p] || r->ckind[p]))) r->map[dst] = (int8_t)(p = ren_alloc(b, 1u << a));
            else ren_kill(r, p);
        } else p = ren_wr(b, dst, a);
        r->used[p] = ++r->tick;
        ren_note(b);
        dst = p;
    }
    xb_u8(b, 0xC5);
    xb_u8(b, (uint8_t)((dst < 8) << 7 | (~a & 15) << 3 | pp));
    xb_u8(b, op);
    xb_u8(b, (uint8_t)(0x80 | (dst & 7) << 3 | m.base));
    xb_u32(b, (uint32_t)m.disp);
}
void x_vex_rrri(xbuf *b, int pp, uint8_t op, int dst, int a, int s, uint8_t imm) { x_vex_rrr(b, pp, op, dst, a, s); xb_u8(b, imm); }
/* these two only with registers' own numbers (no xren): a shift by a count into another register; s where the top bits of m are set, else a */
void x_vex_shift(xbuf *b, uint8_t op, int digit, int dst, int src, uint8_t imm) { if (b->ren) { bad(b); return; } enc_vex(b, 1, 1, 0, op, digit, dst, src); xb_u8(b, imm); }
void x_vex_blend(xbuf *b, bool dbl, int dst, int a, int s, int m) { if (b->ren) { bad(b); return; } enc_vex(b, 3, 1, 0, dbl ? 0x4B : 0x4A, dst, a, s); xb_u8(b, (uint8_t)(m << 4)); }
void x_vex38_rrr(xbuf *b, uint8_t op, int dst, int a, int s) { vex3(b, 2, 1, 0, op, dst, a, s); }
void x_fma231(xbuf *b, uint8_t op, int w, int dst, int a, int s)
{
    if ((op & 0xF8) != 0xB8) { bad(b); return; }
    if (b->ren && okreg(b, dst) && okreg(b, a) && okreg(b, s)) {
        a = ren_rd(b, a); s = ren_rd(b, s);
        int p = ren_rd(b, dst), q = b->ren->frozen || (ren_alone(b->ren, dst) && !b->ren->full[p] && !b->ren->ckind[p]) ? p : ren_alloc(b, 1u << a | 1u << s | 1u << p);
        ren_move(b, q, p);
        ren_kill(b->ren, q);
        b->ren->map[dst] = (int8_t)q;
        ren_note(b);
        dst = q;
    }
    enc_vex(b, 2, 1, w, op, dst, a, s);
}
