/* LOCAL ADDITION (part of jit.c): floating point of vectors, the fused forms and most scalar ones: compute first, then look.
 *
 * The older translators (t_vfp32 and others) let only zero and normal numbers in, found with a dozen instructions for each operand,
 * and sent the rest to the interpreter. Numerical code is full of the rest: a renderer starts every ray with infinite bounds, colours
 * are 0, light fades to nothing. But Intel's result IS ARM's, flags included, for all of these. The two differ only
 *  1. in a NaN: which operand's it is, and the sign of a new one;
 *  2. in a result of exactly the least normal size: ARM looks for a tiny number before rounding, Intel after it;
 *  3. when FPCR.FZ flushes a result to zero: Intel also raises PE (IXC), ARM only UFC. Nothing to do once PE is set, as it soon is;
 *  4. when FZ flushes an operand: ARM raises IDC (FPSR bit 7, kept in hao_cpu), Intel nothing. Nothing to do once IDC is set.
 * 1 and 2 are seen in the result by one comparison. 3 and 4 depend on a state that only grows: it is read once in a block (vf_mode)
 * into [rsp + 4], bit 5: FZ and PE not set yet, bit 6: FZ and IDC not set yet; both 0 for a program without FZ, and for a thread that
 *    has never asked for or set these flags (hao_cpu.fpsr_used): threads that calculate switch FZ on and look at nothing. The first
 *    look of such a thread can miss an earlier IDC, which C has no name for.
 * A NaN is put right behind the block too (vf_nan): unused lanes of vectors with three numbers often have one, for hours. The rare
 * cases (a signalling NaN, several of them in a fused form, FPCR.DN) are left to the interpreter.
 * What is left goes to the interpreter behind the block and leaves the block there: nothing has to be put back into registers, so no
 * jump of an instruction stops the renaming of registers (hao/x86.h).
 *
 * Names of xmm registers: 0, 1 and 8 operands, 9 a result, 10 to 13 work, 14 and 15 free for the part behind the block. 2 to 7 are
 * the scalar cache of jit_fp.inc, which a vector instruction leaves alone.
 */
enum { VF_ADD = 0x58, VF_MUL = 0x59, VF_SUB = 0x5C, VF_MIN = 0x5D, VF_DIV = 0x5E, VF_MAX = 0x5F };
enum { NAN_HELP, NAN_SIGN, NAN_FUSED, NAN_NUMBER, NAN_CHOOSE, NAN_MAX = 8 };      /* vf_part.nan: how vf_nan puts it right */
enum { VF_NAN = 1, VF_TINY = 2, VF_HUGE = 4 };
#define VF_SLOT xm(RSP, 4)
#define VF_CONST(dbl, k) xm(RBX, (int32_t)offsetof(hao_cpu, fpk) + 16 * (3 * (dbl) + (k)))
static const uint64_t vf_constants[6][2] = {
    {0x7fffffff7fffffffull, 0x7fffffff7fffffffull}, {0x0080000000800000ull, 0x0080000000800000ull}, {0x7f7fffff7f7fffffull, 0x7f7fffff7f7fffffull},
    {0x7fffffffffffffffull, 0x7fffffffffffffffull}, {0x0010000000000000ull, 0x0010000000000000ull}, {0x7fefffffffffffffull, 0x7fefffffffffffffull},
};
static int vc_src(tctx *t, unsigned r, int dbl);
static void vc_put(tctx *t, unsigned r, int s, int dbl);
static void vc_drop(tctx *t, unsigned r);

static bool vf_ready(const tctx *t)
{
    return t->warm && t->b.ren && (t->cpu & HAO_CPU_FMA) && (t->cpu & HAO_CPU_AVX2) && t->nvf < MAX_VF && t->ncold < MAX_COLD - 2 * MAX_SIDES - 4;
}
static int vf_pp(bool dbl, bool scalar) { return scalar ? 2 + dbl : dbl; }
/* a jump to or from a part behind the block that changes no register anybody knows about: it does not stop the renaming */
static size_t vf_jcc(tctx *t, int cc)
{
    xren *ren = t->b.ren;
    t->b.ren = NULL;
    size_t j = x_jcc32(&t->b, cc);
    t->b.ren = ren;
    return j;
}
static void vf_mode(tctx *t)
{
    if (t->fpm) return;
    x_mov_ld(&t->b, 4, RAX, xm(RBX, offsetof(hao_cpu, fpsr_used)));
    x_test_rr(&t->b, 0, RAX, RAX);
    struct vf_part *v = &t->vf[t->nvf];
    v->slow = (uint32_t)vf_jcc(t, XCC_NE);
    v->retry = (uint32_t)xb_len(&t->b);
    x_mov_st(&t->b, 4, VF_SLOT, RAX);
    v->mode = true;
    t->cold[t->ncold++] = (struct cold_part){.at = -1, .kind = COLD_VF, .idx = (uint8_t)t->idx, .pos = (uint8_t)t->idx, .side = (uint8_t)t->nvf++};
    t->fpm = true;
}
/* the operands are in the names op[0..n) */
static void vf_begin(tctx *t, bool dbl, bool pe, int n, const int *op)
{
    fl_clobber(t);
    vf_mode(t);
    struct vf_part *v = &t->vf[t->nvf];
    v->mode = false; v->dbl = dbl; v->pe = pe; v->n = (uint8_t)n; v->nj = 0; v->restore = false; v->nan = NAN_HELP;
    for (int k = 0; k < n; k++) v->op[k] = (int8_t)xren_at(&t->b, op[k]);
    v->tmp[0] = (int8_t)xren_spare(&t->b, 14);
    v->tmp[1] = (int8_t)xren_spare(&t->b, 15);
    x_test_mi8(&t->b, VF_SLOT, pe ? 0x60 : 0x40);
    v->slow = (uint32_t)vf_jcc(t, XCC_NE);
    v->retry = (uint32_t)xb_len(&t->b);
}
/* for 0 by infinity Intel raises IE; in FMULX, FRECPS and FRSQRTS that is a number, and ARM raises nothing */
static void vf_quiet(tctx *t) { x_stmxcsr(&t->b, MXCSR_SLOT); t->vf[t->nvf].restore = true; }
static void vf_out(tctx *t, int cc) { struct vf_part *v = &t->vf[t->nvf]; v->jump[v->nj++] = (uint32_t)vf_jcc(t, cc); }
/* A constant in a register: code with vectors uses it again and again; a single number takes it from memory. */
static void vf_register(tctx *t, int x, bool dbl, int k) { vconst(t, x, vf_constants[3 * dbl + k][0], true); }
/* to the interpreter if a lane of r is a NaN (or at least the greatest finite size), or of the least normal size */
static void vf_check(tctx *t, bool dbl, bool scalar, int r, int what)
{
    int cmp = 3;                                                  /* r unordered with itself */
    xmem by = VF_CONST(dbl, what & VF_HUGE ? 2 : 1);
    if (what & (VF_TINY | VF_HUGE)) {
        if (scalar) x_vex_rrm(&t->b, 0, 0x54, 14, r, VF_CONST(dbl, 0));
        else { vf_register(t, 10, dbl, 0); x_vex_rrr(&t->b, 0, 0x54, 14, r, 10); }
        r = 14; cmp = what & VF_HUGE ? 0x15 : 8;         /* not below, or unordered; equal or unordered: without a flag */
    }
    if (scalar) {
        if (what & (VF_TINY | VF_HUGE)) x_sse_rm(&t->b, dbl ? 0x66 : 0, 0x2E, 0, r, by);
        else x_sse_rr(&t->b, dbl ? 0x66 : 0, 0x2E, 0, r, r);
        if (what & VF_HUGE) vf_out(t, XCC_AE);                    /* unordered: ZF, CF and PF */
        vf_out(t, what & VF_TINY ? XCC_E : XCC_P);
        return;
    }
    if (what & (VF_TINY | VF_HUGE)) vf_register(t, 11, dbl, what & VF_HUGE ? 2 : 1);
    x_vex_rrri(&t->b, dbl, 0xC2, 14, r, what & (VF_TINY | VF_HUGE) ? 11 : r, (uint8_t)cmp);
    x_sse_rr(&t->b, dbl ? 0x66 : 0, 0x50, 0, RCX, 14);
    x_test_rr(&t->b, 0, RCX, RCX);
    vf_out(t, XCC_NE);
}
/* right behind vf_check(r): a NaN there is put right as `how` says and comes back here */
static void vf_right(tctx *t, bool scalar, int r, int how)
{
    struct vf_part *v = &t->vf[t->nvf];
    v->res = (int8_t)xren_at(&t->b, r); v->nan = (uint8_t)how; v->scalar = scalar;
    v->after = (uint32_t)xb_len(&t->b);
}
static void vf_end(tctx *t, uint32_t insn)
{
    t->cold[t->ncold++] = (struct cold_part){.site = insn, .at = -1, .kind = COLD_VF, .idx = (uint8_t)t->idx, .pos = (uint8_t)t->idx, .side = (uint8_t)t->nvf++};
}
/* The way for NaNs, in registers' own numbers. The jumps to the interpreter are added to j. */
static int vf_nan(tctx *t, const struct vf_part *v, uint32_t *j)
{
    xbuf *b = &t->b;
    const bool dbl = v->dbl;
    const int A = v->tmp[0], B = v->tmp[1], d = v->res, x = v->op[0], y = v->op[v->n > 1], kind = v->nan & 7;
    const uint8_t pp = dbl;
    int nj = 0;
    if (kind <= NAN_FUSED) {                                      /* is it one, and nothing else? A has the lanes of vf_check */
        if (v->scalar) { x_sse_rr(b, dbl ? 0x66 : 0, 0x2E, 0, d, d); j[nj++] = (uint32_t)x_jcc32(b, XCC_NP); }
        else { x_vex_rrri(b, pp, 0xC2, B, d, d, 3); x_sse38_rr(b, 0x17, B, A); j[nj++] = (uint32_t)x_jcc32(b, XCC_AE); }     /* ptest: no lane of A alone */
    }
    x_test_mi8(b, xm(RBX, (int32_t)offsetof(hao_cpu, fpcr) + 3), 2);   /* DN */
    j[nj++] = (uint32_t)x_jcc32(b, XCC_NE);
    if (kind == NAN_FUSED) {                                      /* no operand is one: the new NaN, + on ARM, - on Intel */
        x_vex_rrri(b, pp, 0xC2, A, x, y, 3); x_vex_rrri(b, pp, 0xC2, B, v->op[2], v->op[2], 3);
        x_vex_rrr(b, 0, 0x56, A, A, B);
        x_sse_rr(b, dbl ? 0x66 : 0, 0x50, 0, RCX, A); x_test_rr(b, 0, RCX, RCX);
        j[nj++] = (uint32_t)x_jcc32(b, XCC_NE);
        x_vex_rrri(b, pp, 0xC2, B, d, d, 3);
        x_vex_shift(b, dbl ? 0x73 : 0x72, 6, B, B, dbl ? 63 : 31);
        x_vex_rrr(b, 0, 0x55, d, B, d);
        return nj;
    }
    for (int k = 0; k < v->n; k++) {                              /* a signalling one: the top bit of the fraction is clear */
        const int o = v->op[k];
        x_vex_rrri(b, pp, 0xC2, A, o, o, 3);
        x_vex_shift(b, dbl ? 0x73 : 0x72, 6, B, o, dbl ? 12 : 9);
        x_vex_rrr(b, 0, 0x55, A, B, A);
        x_sse_rr(b, dbl ? 0x66 : 0, 0x50, 0, RCX, A); x_test_rr(b, 0, RCX, RCX);
        j[nj++] = (uint32_t)x_jcc32(b, XCC_NE);
    }
    if (kind == NAN_SIGN) {                                       /* the first operand that is one, on both; none is: a new one */
        x_vex_rrri(b, pp, 0xC2, A, x, y, 3);
        x_vex_rrri(b, pp, 0xC2, B, d, d, 3);
        x_vex_rrr(b, 0, 0x55, B, A, B);
        x_vex_shift(b, dbl ? 0x73 : 0x72, 6, B, B, dbl ? 63 : 31);
        x_vex_rrr(b, 0, 0x55, d, B, d);
        return nj;
    }
    const uint8_t op = v->nan & NAN_MAX ? VF_MAX : VF_MIN, join = v->nan & NAN_MAX ? 0x54 : 0x56;
    if (kind == NAN_NUMBER) {                                     /* FMAXNM, FMINNM: where one is a NaN, the other one twice */
        x_vex_rrri(b, pp, 0xC2, A, x, x, 3); x_vex_rrri(b, pp, 0xC2, B, y, y, 3);
        x_vex_rrr(b, 0, 0x54, d, A, B);
        x_sse_rr(b, dbl ? 0x66 : 0, 0x50, 0, RCX, d); x_test_rr(b, 0, RCX, RCX);
        j[nj++] = (uint32_t)x_jcc32(b, XCC_NE);                   /* both */
        x_vex_blend(b, dbl, d, x, y, A);
        x_vex_blend(b, dbl, B, y, x, B);
        x_vex_rrr(b, pp, op, A, d, B); x_vex_rrr(b, pp, op, d, B, d); x_vex_rrr(b, 0, join, d, A, d);
        return nj;
    }
    /* FMAX, FMIN: the first NaN, as a sum gives it; the other lanes as ever, with 0 and 0 where one is */
    x_vex_rrri(b, pp, 0xC2, A, x, y, 3);
    x_vex_rrr(b, 0, 0x55, d, A, x); x_vex_rrr(b, 0, 0x55, B, A, y);
    x_vex_rrr(b, pp, op, A, d, B); x_vex_rrr(b, pp, op, d, B, d); x_vex_rrr(b, 0, join, d, A, d);
    x_vex_rrri(b, pp, 0xC2, A, x, y, 3);
    x_vex_rrr(b, 0, 0x54, B, A, y); x_vex_rrr(b, 0, 0x54, A, A, x);
    x_vex_rrr(b, pp, 0x58, A, A, B);
    x_vex_rrr(b, 0, 0x56, d, d, A);
    return nj;
}
static void vf_cold(tctx *t, uint32_t insn, int k, uint64_t pc)
{
    struct vf_part *v = &t->vf[k];
    xren *ren = t->b.ren;
    uint32_t j[16];
    int nj = 0;
    t->b.ren = NULL;
    x_patch32(&t->b, v->slow, xb_len(&t->b));
    if (v->mode) {
        x_stmxcsr(&t->b, VF_SLOT); x_mov_ld(&t->b, 4, RAX, VF_SLOT);
        x_mov_rr(&t->b, 0, RCX, RAX); x_unary(&t->b, XNOT, 0, RCX); x_alu_ri(&t->b, XAND, 0, RCX, 0x20);
        x_mov_ld(&t->b, 4, RDX, xm(RBX, offsetof(hao_cpu, fpsr))); x_shift_ri(&t->b, XSHR, 0, RDX, 1); x_unary(&t->b, XNOT, 0, RDX);
        x_alu_ri(&t->b, XAND, 0, RDX, 0x40); x_alu_rr(&t->b, XOR_, 0, RCX, RDX);
        x_shift_ri(&t->b, XSHR, 0, RAX, 9); x_alu_ri(&t->b, XAND, 0, RAX, 0x40);           /* FTZ, set together with DAZ */
        x_mov_rr(&t->b, 0, RDX, RAX); x_shift_ri(&t->b, XSHR, 0, RDX, 1); x_alu_rr(&t->b, XOR_, 0, RAX, RDX);
        x_alu_rr(&t->b, XAND, 0, RAX, RCX);
        x_patch32(&t->b, x_jmp32(&t->b), v->retry);
        t->b.ren = ren;
        return;
    }
    if (v->pe) { x_test_mi8(&t->b, VF_SLOT, 0x20); j[nj++] = (uint32_t)x_jcc32(&t->b, XCC_NE); }
    for (int q = 0; q < v->n; q++) {                              /* 0 to a comparison under DAZ, but not 0: one that is flushed */
        const int a = v->tmp[0], b = v->tmp[1], x = v->op[q];
        x_vex_rrr(&t->b, 0, 0x57, b, b, b);
        x_vex_rrri(&t->b, v->dbl, 0xC2, a, x, b, 0);
        x_vex_rrr(&t->b, 1, v->dbl ? 0xD4 : 0xFE, b, x, x);
        x_sse38_rr(&t->b, 0x17, a, b);                            /* ptest: no bit in both */
        j[nj++] = (uint32_t)x_jcc32(&t->b, XCC_NE);
    }
    x_patch32(&t->b, x_jmp32(&t->b), v->retry);
    if (v->nan) {
        for (int q = 0; q < v->nj; q++) x_patch32(&t->b, v->jump[q], xb_len(&t->b));
        nj += vf_nan(t, v, j + nj);
        x_patch32(&t->b, x_jmp32(&t->b), v->after);
        v->nj = 0;
    }
    for (int q = 0; q < v->nj && v->restore; q++) x_patch32(&t->b, v->jump[q], xb_len(&t->b));
    if (v->restore) x_ldmxcsr(&t->b, MXCSR_SLOT);
    for (int q = 0; q < nj; q++) x_patch32(&t->b, j[q], xb_len(&t->b));
    for (int q = 0; q < v->nj && !v->restore; q++) x_patch32(&t->b, v->jump[q], xb_len(&t->b));
    t->b.ren = ren;
    t->in_eflags = t->dirty = false;
    helper(t, insn, pc, true);
    if (!t->dry) st_helper--;                                     /* counted as native */
    gaddr(t, RAX, pc + 4);
    exit_indirect(t, DX_OTHER);
}

/* d = a op b */
static void vf_arith(tctx *t, uint32_t insn, int op, bool quiet, bool dbl, bool scalar, int d, int a, int b)
{
    vf_begin(t, dbl, true, a == b ? 1 : 2, (int[]){a, b});
    if (quiet) vf_quiet(t);
    x_vex_rrr(&t->b, vf_pp(dbl, scalar), (uint8_t)op, d, a, b);
    vf_check(t, dbl, scalar, d, VF_NAN | VF_TINY);
    if (!quiet) vf_right(t, scalar, d, NAN_SIGN);
    vf_end(t, insn);
}
/* d = +- a * b +- c, op as in the encoding of VFMADD231 */
static void vf_fma(tctx *t, uint32_t insn, uint8_t op, bool dbl, bool scalar, int d, int a, int b, int c, int what)
{
    vf_begin(t, dbl, true, 3, (int[]){a, b, c});
    if (!(what & VF_TINY)) vf_quiet(t);
    x_sse_rr(&t->b, 0x66, 0x6F, 0, d, c);
    x_fma231(&t->b, op | scalar, dbl, d, a, b);
    vf_check(t, dbl, scalar, d, what);
    if (what & VF_TINY) vf_right(t, scalar, d, NAN_FUSED);
    vf_end(t, insn);
}
/* The larger or smaller one. MAXPS gives its second operand for two zeros, ARM +0 for the larger, -0 for the smaller: taken both ways
 * round and joined; where they are equal and not 0 the two are the same bits. */
static void vf_choose(tctx *t, bool max, bool dbl, bool scalar, int d, int a, int b)
{
    const int pp = vf_pp(dbl, scalar), op = max ? VF_MAX : VF_MIN;
    x_vex_rrr(&t->b, pp, (uint8_t)op, 12, a, b);
    x_vex_rrr(&t->b, pp, (uint8_t)op, 13, b, a);
    x_vex_rrr(&t->b, 0, max ? 0x54 : 0x56, d, 12, 13);
}
static void vf_minmax(tctx *t, uint32_t insn, bool max, bool number, bool dbl, bool scalar, int d, int a, int b)
{
    vf_begin(t, dbl, false, a == b ? 1 : 2, (int[]){a, b});
    xren_spare(&t->b, d);
    if (scalar) { x_sse_rr(&t->b, dbl ? 0x66 : 0, 0x2E, 0, a, b); vf_out(t, XCC_P); }
    else {
        x_vex_rrri(&t->b, dbl, 0xC2, 14, a, b, 3);
        x_sse_rr(&t->b, dbl ? 0x66 : 0, 0x50, 0, RCX, 14);
        x_test_rr(&t->b, 0, RCX, RCX);
        vf_out(t, XCC_NE);
    }
    vf_choose(t, max, dbl, scalar, d, a, b);
    vf_right(t, scalar, d, (number ? NAN_NUMBER : NAN_CHOOSE) | (max ? NAN_MAX : 0));
    vf_end(t, insn);
}
/* all bits where a is equal to, not below, above b; Intel raises IE for the NaNs for which ARM raises IOC */
static void vf_compare(tctx *t, uint32_t insn, int pred, bool dbl, bool scalar, int d, int a, int b)
{
    vf_begin(t, dbl, false, a == b ? 1 : 2, (int[]){a, b});
    x_vex_rrri(&t->b, vf_pp(dbl, scalar), 0xC2, d, a, b, (uint8_t)pred);
    vf_end(t, insn);
}
enum { VF_EQ = 0, VF_LT = 1, VF_LE = 2, VF_GE = 13, VF_GT = 14 };

static void vf_abs(tctx *t, bool dbl, int d, int a)
{
    x_vex_rrm(&t->b, 0, 0x54, d, a, VF_CONST(dbl, 0));
}
/* the operand in name `to`, or where the scalar cache has it, with zero above it */
static int vf_get(tctx *t, unsigned r, int to, int Q, bool scalar, bool dbl)
{
    if (scalar) return VC_XMM(vc_src(t, r, dbl));
    vld(t, to, r);
    if (!Q) x_sse_rr(&t->b, 0xF3, 0x7E, 0, to, to);
    return to;
}
/* element idx of r, in all lanes of name `to` (Q: four) or alone */
static void vf_element(tctx *t, unsigned r, int to, int Q, bool scalar, bool dbl, int idx)
{
    vld(t, to, r);
    x_sse_rri(&t->b, 0x66, 0x70, to, to, (uint8_t)(dbl ? idx ? 0xEE : 0x44 : 0x55 * idx));
    if (scalar) {
        if (dbl) x_sse_rr(&t->b, 0xF3, 0x7E, 0, to, to);
        else { x_sse_shift_ri(&t->b, 0x73, 3, to, 12); }
    } else if (!Q) x_sse_rr(&t->b, 0xF3, 0x7E, 0, to, to);
}

/* Vector forms, and the scalar ones among the vector instructions */
static bool t_vf(tctx *t, uint32_t i, uint64_t pc)
{
    (void)pc;
    if (!vf_ready(t) || (i & 0x8E000000) != 0x0E000000) return false;
    const bool scalar = BIT(i, 28), dbl = BIT(i, 22), U = BIT(i, 29), hi = BIT(i, 23);
    const int Q = BIT(i, 30);
    const unsigned rd = BITS(i, 4, 0), rn = BITS(i, 9, 5), rm = BITS(i, 20, 16);
    if (scalar ? !Q : dbl && !Q) return false;
    int d = 9, a, b = 1;
    enum { NONE, ARITH, FUSED, STEP, CHOOSE, COMPARE } kind = NONE;
    int op = 0;
    bool pairs = false, absolute = false, before = false, quiet = false, number = false;     /* number: FMAXNM and the like */

    if ((i & 0x8F200400) == 0x0E200400 && BITS(i, 15, 11) >= 0x18) {                       /* three registers */
        switch (U << 6 | hi << 5 | BITS(i, 13, 11)) {
        case 0x00: case 0x06: case 0x20: case 0x26: case 0x40: case 0x46: case 0x60: case 0x66:        /* FMAXNM FMAX FMINNM FMIN, of pairs */
            kind = CHOOSE; op = !hi; pairs = U; number = !BIT(i, 12); break;
        case 0x01: kind = FUSED; op = 0xB8; break;                                        /* FMLA */
        case 0x21: kind = FUSED; op = 0xBC; break;                                        /* FMLS */
        case 0x02: kind = ARITH; op = VF_ADD; break;
        case 0x22: kind = ARITH; op = VF_SUB; break;
        case 0x42: kind = ARITH; op = VF_ADD; pairs = true; break;
        case 0x62: kind = ARITH; op = VF_SUB; absolute = true; break;                     /* FABD */
        case 0x03: case 0x43: kind = ARITH; op = VF_MUL; quiet = !U; break;               /* FMULX, FMUL */
        case 0x47: kind = ARITH; op = VF_DIV; break;
        case 0x04: kind = COMPARE; op = VF_EQ; break;
        case 0x44: kind = COMPARE; op = VF_GE; break;
        case 0x64: kind = COMPARE; op = VF_GT; break;
        case 0x45: kind = COMPARE; op = VF_GE; before = true; break;                      /* FACGE */
        case 0x65: kind = COMPARE; op = VF_GT; before = true; break;                      /* FACGT */
        case 0x07: kind = STEP; op = 2; break;                                            /* FRECPS */
        case 0x27: kind = STEP; op = 3; break;                                            /* FRSQRTS */
        default: return false;
        }
        if (scalar && (pairs || kind == CHOOSE || kind == FUSED || (kind == ARITH && !absolute && !(op == VF_MUL && !U)))) return false;     /* not allocated */
        a = vf_get(t, rn, 0, Q, scalar, dbl);
        b = !scalar && rm == rn && !pairs ? a : vf_get(t, rm, 1, Q, scalar, dbl);
        if (pairs) {
            if (dbl) { x_vex_rrr(&t->b, 1, 0x14, 12, a, b); x_vex_rrr(&t->b, 1, 0x15, 13, a, b); }        /* unpcklpd, unpckhpd */
            else if (Q) { x_vex_rrri(&t->b, 0, 0xC6, 12, a, b, 0x88); x_vex_rrri(&t->b, 0, 0xC6, 13, a, b, 0xDD); }
            else {
                x_vex_rrr(&t->b, 0, 0x14, 12, a, b);                                      /* n0 m0 n1 m1 */
                x_sse_rr(&t->b, 0x66, 0x6F, 0, 13, 12);
                x_sse_shift_ri(&t->b, 0x73, 3, 13, 8);
                x_sse_rr(&t->b, 0xF3, 0x7E, 0, 12, 12);
            }
            x_sse_rr(&t->b, 0x66, 0x6F, 0, 0, 12); x_sse_rr(&t->b, 0x66, 0x6F, 0, 1, 13);
            a = 0; b = 1;
        }
    } else if (scalar && U && (i & 0x013F0C00) == 0x300800 && (BITS(i, 15, 12) == 0xD ? !hi : BITS(i, 15, 12) == 0xC || BITS(i, 15, 12) == 0xF)) {     /* the two of one register */
        kind = BITS(i, 15, 12) == 0xD ? ARITH : CHOOSE; op = kind == ARITH ? VF_ADD : !hi; number = BITS(i, 15, 12) == 0xC;
        vf_element(t, rn, 0, 1, true, dbl, 0); vf_element(t, rn, 1, 1, true, dbl, 1);
        a = 0;
    } else if ((i & 0x8F000400) == 0x0F000000 && hi) {                                    /* by element */
        const unsigned o = BITS(i, 15, 12);
        const int idx = dbl ? (int)BIT(i, 11) : (int)(BIT(i, 11) << 1 | BIT(i, 21));
        if ((o != 9 && (U || (o != 1 && o != 5))) || (dbl && BIT(i, 21))) return false;
        a = vf_get(t, rn, 0, Q, scalar, dbl);
        vf_element(t, rm, 1, Q, scalar, dbl, idx);
        if (o == 9) { kind = ARITH; op = VF_MUL; quiet = U; } else { kind = FUSED; op = o == 1 ? 0xB8 : 0xBC; }
    } else if ((i & 0x8FBFFC00) == 0x0EA1F800 && U && !scalar) {                          /* FSQRT: never tiny */
        a = vf_get(t, rn, 0, Q, false, dbl);
        vf_begin(t, dbl, false, 1, &a);
        x_sse_rr(&t->b, dbl ? 0x66 : 0, 0x51, 0, 9, a);
        vf_check(t, dbl, false, 9, VF_NAN);
        vf_right(t, false, 9, NAN_SIGN);
        vf_end(t, i);
        vst(t, rd, 9, Q);
        vc_drop(t, rd);
        return true;
    } else if ((i & 0x8FBF0C00) == 0x0EA00800 && BITS(i, 15, 12) >= 0xC && BITS(i, 15, 12) <= 0xE) {   /* compared with 0 */
        switch (U << 4 | BITS(i, 15, 12)) {
        case 0x0C: op = VF_GT; break;
        case 0x1C: op = VF_GE; break;
        case 0x0D: op = VF_EQ; break;
        case 0x1D: op = VF_LE; break;
        case 0x0E: op = VF_LT; break;
        default: return false;
        }
        a = vf_get(t, rn, 0, Q, scalar, dbl);
        vf_begin(t, dbl, false, 1, &a);
        vzero(t, 1);
        if (scalar) d = VC_XMM(vc_new(t));
        x_vex_rrri(&t->b, vf_pp(dbl, scalar), 0xC2, d, a, 1, (uint8_t)op);
        vf_end(t, i);
        if (scalar) vc_put(t, rd, d - 2, dbl); else { vst(t, rd, d, Q); vc_drop(t, rd); }
        return true;
    } else if (!scalar && (i & 0x8F3E0C00) == 0x0E200800 && ((i & 0x1F000) == 0x18000 || (i & 0x1F000) == 0x19000)) {     /* FRINT, not FRINTA */
        static const int8_t mode[8] = {8, 9, 10, 11, -1, 4, -1, 12};                      /* U:hi:bit 12, see below */
        const int m = (int)(BIT(i, 12) | hi << 1 | U << 2);                               /* N 0, M 1, P 2, Z 3, A 4, X 5, I 7 */
        if (mode[m] < 0) return false;
        a = vf_get(t, rn, 0, Q, false, dbl);
        vf_begin(t, dbl, false, 1, &a);
        x_sse3a_rri(&t->b, dbl ? 0x09 : 0x08, 9, a, (uint8_t)mode[m]);
        vf_check(t, dbl, false, 9, VF_NAN);
        vf_right(t, false, 9, NAN_SIGN);
        vf_end(t, i);
        vst(t, rd, 9, Q);
        vc_drop(t, rd);
        return true;
    } else if (!scalar && Q && U && !dbl && ((i & 0x013FFC00) == 0x30C800 || (i & 0x013FFC00) == 0x30F800)) {      /* FMAXNMV FMAXV, FMINNMV FMINV */
        vld(t, 0, rn);
        vf_begin(t, false, false, 1, (int[]){0});
        x_vex_rrri(&t->b, 0, 0xC2, 14, 0, 0, 3);
        x_sse_rr(&t->b, 0, 0x50, 0, RCX, 14);
        x_test_rr(&t->b, 0, RCX, RCX);
        vf_out(t, XCC_NE);
        x_sse_rri(&t->b, 0x66, 0x70, 1, 0, 0xEE);
        vf_choose(t, !hi, false, false, 9, 0, 1);
        x_sse_rri(&t->b, 0x66, 0x70, 1, 9, 0x55);
        vf_choose(t, !hi, false, false, 8, 9, 1);
        x_sse_shift_ri(&t->b, 0x73, 7, 8, 12); x_sse_shift_ri(&t->b, 0x73, 3, 8, 12);
        vf_end(t, i);
        vst(t, rd, 8, 1);
        vc_drop(t, rd);
        return true;
    } else return false;

    int c = 8;
    if (kind == FUSED) c = scalar ? VC_XMM(vc_src(t, rd, dbl)) : (vld(t, 8, rd), 8);
    if (kind == FUSED && !scalar && !Q) x_sse_rr(&t->b, 0xF3, 0x7E, 0, 8, 8);
    if (before) {
        vf_abs(t, dbl, 0, a);
        if (b != a) { vf_abs(t, dbl, 1, b); b = 1; } else b = 0;
        a = 0;
    }
    if (scalar) d = VC_XMM(vc_new(t));
    switch (kind) {
    case ARITH:
        if (op == VF_DIV && !Q) {                                                         /* no 0 by 0 in the unused lanes */
            x_sse_rri(&t->b, 0x66, 0x70, 0, a, 0x44); if (b != a) { x_sse_rri(&t->b, 0x66, 0x70, 1, b, 0x44); b = 1; } else b = 0;
            a = 0;
        }
        vf_arith(t, i, op, quiet, dbl, scalar, d, a, b);
        if (absolute) vf_abs(t, dbl, d, d);
        break;
    case FUSED: vf_fma(t, i, (uint8_t)op, dbl, scalar, d, a, b, c, VF_NAN | VF_TINY); break;
    case STEP:                                                                            /* 2 - a * b; (3 - a * b) / 2, the half always exact */
        vconst(t, 8, op == 2 ? dbl ? 0x4000000000000000ull : 0x4000000040000000ull : dbl ? 0x4008000000000000ull : 0x4040000040400000ull, Q && !scalar);
        if (scalar && !dbl) { x_sse_shift_ri(&t->b, 0x73, 7, 8, 12); x_sse_shift_ri(&t->b, 0x73, 3, 8, 12); }
        vf_fma(t, i, 0xBC, dbl, scalar, d, a, b, 8, op == 2 ? VF_NAN : VF_NAN | VF_HUGE);
        if (op == 3) {
            vconst(t, 11, dbl ? 0x3fe0000000000000ull : 0x3f0000003f000000ull, true);
            x_vex_rrr(&t->b, vf_pp(dbl, scalar), 0x59, d, d, 11);
        }
        break;
    case CHOOSE: vf_minmax(t, i, op, number, dbl, scalar, d, a, b); break;
    default: vf_compare(t, i, op, dbl, scalar, d, a, b); break;
    }
    if (scalar) { vc_put(t, rd, d - 2, dbl); return true; }
    vst(t, rd, d, Q);
    vc_drop(t, rd);
    return true;
}
