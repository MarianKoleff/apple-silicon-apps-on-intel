/* LOCAL ADDITION (part of jit.c): scalar floating point in blocks made by the JIT.
 *
 * Every V register used to be read from hao_cpu and written back by each instruction, with 50 bytes of checks around each
 * operation: an operand or result for which Intel and ARM set FPSR differently (denormal and tiny numbers, NaN results) goes to
 * the interpreter. Here
 *  - values stay in xmm2 to xmm7 from one instruction to the next (vc_*; write-through, as the register cache of general registers);
 *  - what is known about a value's size (vi: from a conversion of an integer, a constant, an earlier check) saves the checks;
 *  - the way to the interpreter is behind the block (COLD_HELP) and returns to it with every register as it was. The number that
 *    went there failed a check, though: when a later instruction relies on that check (vi_use), the block is left instead.
 * An instruction that is not handled here or known to leave xmm2 to xmm7 alone empties the cache (vc_keeps).
 */
#define V_ANY 5000                       /* vi.hi: may be infinite or a NaN; lo still holds for the others */
/* what a handler's change of a V register must also reach (hao_jit_locate_vregs), as of the offset looked for */
static void vc_note(tctx *t)
{
    if (!t->loc_v || xb_len(&t->b) > t->loc_rel) return;
    memcpy(t->loc_v->vreg, t->vreg, sizeof t->vreg);
    memcpy(t->loc_v->vdbl, t->vdbl, sizeof t->vdbl);
}
static void vc_reset(tctx *t) { memset(t->vreg, -1, sizeof t->vreg); memset(t->vi, 0, sizeof t->vi); vc_note(t); }
static void vc_drop(tctx *t, unsigned r)
{
    for (int s = 0; s < VC_SLOTS; s++) if (t->vreg[s] == (int)r) t->vreg[s] = -1;
    t->vi[r].width = 0;
    vc_note(t);
}
static void vc_bind(tctx *t, unsigned r, int s, int dbl)
{
    t->vreg[s] = (int8_t)r; t->vdbl[s] = (uint8_t)dbl; t->vused[s] = ++t->vtick;
    vc_note(t);
}
static int vc_find(tctx *t, unsigned r, int dbl)
{
    for (int s = 0; s < VC_SLOTS; s++)
        if (t->vreg[s] == (int)r && t->vdbl[s] == dbl) { t->vused[s] = ++t->vtick; t->vpin |= 1u << s; return s; }
    return -1;
}
static int vc_new(tctx *t)
{
    int best = -1;
    for (int s = 0; s < VC_SLOTS; s++) {
        if (t->vpin >> s & 1) continue;
        if (t->vreg[s] < 0) { best = s; break; }
        if (best < 0 || t->vused[s] < t->vused[best]) best = s;
    }
    t->vreg[best] = -1;
    vc_note(t);
    t->vpin |= 1u << best;
    return best;
}
/* the slot with r's value, zero above it */
static int vc_src(tctx *t, unsigned r, int dbl)
{
    int s = vc_find(t, r, dbl);
    if (s >= 0) return s;
    s = vc_new(t);
    fp_load(t, VC_XMM(s), r, dbl);
    vc_bind(t, r, s, dbl);
    return s;
}
/* slot s, zero above the value, is r's new value */
static void vc_put(tctx *t, unsigned r, int s, int dbl)
{
    vc_drop(t, r);
    x_sse_rm(&t->b, 0, 0x11, 0, VC_XMM(s), VR(r));               /* movups */
    vc_bind(t, r, s, dbl);
}
static void vi_set(tctx *t, unsigned r, int dbl, int lo, int hi)
{
    t->vi[r].width = dbl ? 8 : 4;
    t->vi[r].lo = (int16_t)(lo < -3000 ? -3000 : lo); t->vi[r].hi = (int16_t)(hi > V_ANY ? V_ANY : hi);
    t->vi[r].dep = 0;
}
/* a later check is left out, or a result is known not to be a NaN, because of what is known of r */
static void vi_use(tctx *t, unsigned r) { t->vneed |= t->vi[r].dep & ~(1ull << t->nhelps); }
static bool vi_known(const tctx *t, unsigned r, int dbl) { return t->vi[r].width == (dbl ? 8 : 4); }
static bool vi_finite(const tctx *t, unsigned r, int dbl) { return vi_known(t, r, dbl) && t->vi[r].hi < V_ANY; }

/* the jumps j[0..n) go to the interpreter for this instruction, which then continues here (or at `back`) */
static void cold_helper(tctx *t, uint32_t insn, const size_t *j, int n, size_t back)
{
    if (!n) return;
    int k = t->nhelps++;
    for (int q = 0; q < n; q++) t->helps[k].jump[q] = (uint32_t)j[q];
    t->helps[k].n = (uint8_t)n;
    t->helps[k].back = (uint32_t)back;
    rc_state regs = rc_save(t);
    memcpy(&t->helps[k].regs, &regs, sizeof regs);
    memcpy(t->helps[k].vreg, t->vreg, sizeof t->vreg);
    memcpy(t->helps[k].vdbl, t->vdbl, sizeof t->vdbl);
    if (t->b.ren) {                                               /* only these are loaded again behind the interpreter */
        uint32_t live = 0;
        for (int s = 0; s < VC_SLOTS; s++) if (t->vreg[s] >= 0) live |= 1u << VC_XMM(s);
        xren_trim(&t->b, live);
        memcpy(t->helps[k].map, t->ren.map, sizeof t->ren.map);
    }
    t->cold[t->ncold++] = (struct cold_part){.site = insn, .at = -1, .kind = COLD_HELP, .idx = (uint8_t)t->idx, .pos = (uint8_t)t->idx, .side = (uint8_t)k};
}
static void cold_help(tctx *t, uint32_t insn, int k, uint64_t pc)
{
    for (int q = 0; q < t->helps[k].n; q++) x_patch32(&t->b, t->helps[k].jump[q], xb_len(&t->b));
    t->in_eflags = t->dirty = false;
    helper(t, insn, pc, true);
    if (!t->dry) st_helper--;                                     /* counted as native */
    if (t->vneed >> k & 1) {
        gaddr(t, RAX, pc + 4);
        exit_indirect(t, DX_OTHER);
        return;
    }
    rc_state regs;
    memcpy(&regs, &t->helps[k].regs, sizeof regs);
    xren_place(&t->b, t->helps[k].map);
    for (int s = 0; s < VC_SLOTS; s++) if (t->helps[k].vreg[s] >= 0) {
        fp_load(t, VC_XMM(s), (unsigned)t->helps[k].vreg[s], t->helps[k].vdbl[s]);
        vc_bind(t, (unsigned)t->helps[k].vreg[s], s, t->helps[k].vdbl[s]);
    }
    for (int s = 0; s < RC_SLOTS; s++) if (regs.regs[s]) x_mov_ld(&t->b, 8, rc_host[s], XR(__builtin_ctz(regs.regs[s])));
    rc_back(t, &regs);
    size_t to = x_jmp32(&t->b);
    xren *ren = t->b.ren;
    t->b.ren = NULL;                                              /* everything is where it was: no x_label */
    x_patch32(&t->b, to, t->helps[k].back);
    t->b.ren = ren;
}

/* Unless r is known to be 0 or at least 2^lo in size (and below 2^hi, if hi): a check, and the jump out in j. Changes rax, EFLAGS. */
static int vi_check(tctx *t, unsigned r, int s, int dbl, int lo, int hi, size_t *j)
{
    if (vi_known(t, r, dbl) && t->vi[r].lo >= lo && (!hi || t->vi[r].hi < hi)) { vi_use(t, r); return 0; }
    const uint64_t own = 1ull << t->nhelps, before = vi_known(t, r, dbl) ? t->vi[r].dep : 0;
    uint32_t low = dbl ? (uint32_t)(lo + 1023) << 21 : (uint32_t)(lo + 127) << 24;
    x_sse_rr(&t->b, 0x66, 0x7E, dbl, VC_XMM(s), RAX);             /* movq rax / movd eax, xmm */
    if (!hi) {
        x_lea(&t->b, dbl, RAX, xmi(RAX, RAX, 1, -1));             /* twice the size, less 1: zero comes out on top */
        if (dbl) x_shift_ri(&t->b, XSHR, 1, RAX, 32);
        x_alu_ri(&t->b, XCMP, 0, RAX, (int32_t)low);
        *j = x_jcc32(&t->b, XCC_B);
        vi_set(t, r, dbl, lo, vi_known(t, r, dbl) ? t->vi[r].hi : V_ANY);
        t->vi[r].dep = own | before;
        return 1;
    }
    x_alu_rr(&t->b, XADD, dbl, RAX, RAX);
    size_t zero = x_jcc8(&t->b, XCC_E);
    if (dbl) x_shift_ri(&t->b, XSHR, 1, RAX, 32);
    x_alu_ri(&t->b, XSUB, 0, RAX, (int32_t)low);
    x_alu_ri(&t->b, XCMP, 0, RAX, (int32_t)((uint32_t)(hi - lo) << (dbl ? 21 : 24)));
    *j = x_jcc32(&t->b, XCC_AE);
    x_patch8(&t->b, zero, xb_len(&t->b));
    vi_set(t, r, dbl, lo, hi - 1);
    t->vi[r].dep = own;
    return 1;
}

/* FCMP: which condition of UCOMIS says the same as an ARM condition, with the operands swapped or not. EQ and NE take two. */
static const struct { int8_t swap; uint8_t cc; } fcmp_cc[14] = {
    {-1, XCC_E}, {-1, XCC_NE}, {1, XCC_BE}, {1, XCC_A}, {1, XCC_A}, {1, XCC_BE}, {-1, XCC_P}, {-1, XCC_NP},
    {1, XCC_B}, {1, XCC_AE}, {0, XCC_AE}, {0, XCC_B}, {0, XCC_A}, {0, XCC_BE}};
/* how many B.cond behind an FCMP can use the flags of UCOMIS: all that read NZCV; else 0 */
static int fcmp_branches(const tctx *t, uint64_t pc, int *swap)
{
    int m = 0;
    *swap = 0;
    for (int k = t->idx + 1, s = -1; k < t->n; k++) {
        uint64_t to;
        uint32_t i = t->insns[k];
        if ((i & 0xFF000000) != 0x54000000 || BITS(i, 3, 0) >= 14) return 0;
        int w = fcmp_cc[BITS(i, 3, 0)].swap;
        if (w >= 0) { if (s >= 0 && s != w) return 0; s = w; *swap = w; }
        (void)cond_branch(i, pc + 4u * (unsigned)(k - t->idx), &to);
        if (exit_live(t, to)) return 0;
        m++;
        if (!(k == t->n - 1 ? exit_live(t, pc + 4u * (unsigned)(k + 1 - t->idx)) : t->live_out[k])) return m;
    }
    return 0;
}

static void fcmp_branch(tctx *t, unsigned cond, uint64_t target)
{
    if (cond == 0) {                                              /* EQ: equal, and not unordered */
        size_t skip = x_jcc8(&t->b, XCC_P);
        branch_on(t, XCC_E, target);
        x_patch8(&t->b, skip, xb_len(&t->b));
        return;
    }
    if (cond == 1) branch_on(t, XCC_P, target);
    branch_on(t, fcmp_cc[cond].cc, target);
}

static bool t_fp_fast(tctx *t, uint32_t i, uint64_t pc)
{
    unsigned type = BITS(i, 23, 22), rd = BITS(i, 4, 0), rn = BITS(i, 9, 5), rm = BITS(i, 20, 16);
    if (!t->warm || type > 1 || t->nhelps == MAX_HELPS || t->ncold > MAX_COLD - 2 * MAX_SIDES - 3 || !(t->cpu & HAO_CPU_FMA)) return false;
    int dbl = type == 1, pp = dbl ? 3 : 2, pfx = dbl ? 0xF2 : 0xF3;
    const int least = dbl ? -1022 : -126, most = dbl ? 1024 : 128, add_lo = dbl ? -969 : -102, mul_e = dbl ? 500 : 50;
    size_t j[4];
    int nj = 0;
    if ((i & 0xFF200C00) == 0x1E200800 && BITS(i, 15, 12) <= 8 && (BITS(i, 15, 12) < 4 || BITS(i, 15, 12) == 8)) {     /* FMUL FDIV FADD FSUB FNMUL */
        static const uint8_t ops[4] = {0x59, 0x5E, 0x58, 0x5C};
        unsigned op = BITS(i, 15, 12);
        fl_clobber(t);
        int a = vc_src(t, rn, dbl), b = vc_src(t, rm, dbl);
        bool sum = op == 2 || op == 3, div = op == 1;
        const bool both = vi_finite(t, rn, dbl) && vi_finite(t, rm, dbl);
        /* nothing to ask of the operands or of the result: as below; else the result says it all (jit_vf.inc) */
        const bool sure = both && !div && (sum ? t->vi[rn].lo >= add_lo && t->vi[rm].lo >= add_lo : t->vi[rn].lo + t->vi[rm].lo >= least && t->vi[rn].hi + t->vi[rm].hi + 2 < most);
        if (!sure && vf_ready(t)) {
            int d = vc_new(t);
            vf_arith(t, i, ops[op & 3], false, dbl, true, VC_XMM(d), VC_XMM(a), VC_XMM(b));
            if (op == 8) {
                vconst(t, 11, dbl ? 0x8000000000000000ull : 0x80000000u, false);
                x_sse_rr(&t->b, 0x66, 0xEF, 0, VC_XMM(d), 11);
            }
            vc_put(t, rd, d, dbl);
            return true;
        }
        int alo = t->vi[rn].lo, ahi = t->vi[rn].hi, blo = t->vi[rm].lo, bhi = t->vi[rm].hi;
        if (sum) {
            nj += vi_check(t, rn, a, dbl, add_lo, 0, &j[nj]);
            if (rm != rn) nj += vi_check(t, rm, b, dbl, add_lo, 0, &j[nj]);
        } else if (!both || (div ? alo - bhi - 2 < least || ahi - blo + 2 >= most : alo + blo < least || ahi + bhi + 2 >= most)) {
            nj += vi_check(t, rn, a, dbl, -mul_e, mul_e, &j[nj]);
            if (rm != rn) nj += vi_check(t, rm, b, dbl, -mul_e, mul_e, &j[nj]);
        } else { vi_use(t, rn); vi_use(t, rm); }
        alo = t->vi[rn].lo, ahi = t->vi[rn].hi, blo = t->vi[rm].lo, bhi = t->vi[rm].hi;
        bool finite = ahi < V_ANY && bhi < V_ANY && !div;
        if (finite) { vi_use(t, rn); vi_use(t, rm); }
        const uint64_t dep = t->vi[rn].dep | t->vi[rm].dep | 1ull << t->nhelps;
        int d = vc_new(t), x = VC_XMM(d);
        x_vex_rrr(&t->b, pp, ops[op & 3], x, VC_XMM(a), VC_XMM(b));
        if (op == 8) {                                            /* the sign turned (a NaN goes to the interpreter) */
            x_mov_ri(&t->b, RAX, dbl ? 0x8000000000000000ull : 0x80000000u);
            x_sse_rr(&t->b, 0x66, 0x6E, 1, 0, RAX);
        }
        if (!finite) {
            x_sse_rr(&t->b, dbl ? 0x66 : 0, 0x2E, 0, x, x);       /* ucomis: a NaN */
            j[nj++] = x_jcc32(&t->b, XCC_P);
        }
        if (op == 8) x_sse_rr(&t->b, 0x66, 0xEF, 0, x, 0);
        vc_put(t, rd, d, dbl);
        if (sum) { int lo = alo < blo ? alo : blo, hi = ahi > bhi ? ahi : bhi; vi_set(t, rd, dbl, lo - (dbl ? 53 : 24), finite && hi + 2 < most ? hi + 2 : V_ANY); }
        else if (div) vi_set(t, rd, dbl, alo - bhi - 2, V_ANY);
        else vi_set(t, rd, dbl, alo + blo, ahi + bhi + 2);
        t->vi[rd].dep = dep;
        cold_helper(t, i, j, nj, xb_len(&t->b));
        return true;
    }
    if ((i & 0xFF200C00) == 0x1E200800 && BITS(i, 15, 12) >= 4 && BITS(i, 15, 12) < 8 && vf_ready(t)) {     /* FMAX FMIN FMAXNM FMINNM */
        int a = vc_src(t, rn, dbl), b = vc_src(t, rm, dbl), d = vc_new(t);
        vf_minmax(t, i, !BIT(i, 12), BIT(i, 13), dbl, true, VC_XMM(d), VC_XMM(a), VC_XMM(b));
        vc_put(t, rd, d, dbl);
        return true;
    }
    if ((i & 0xFF000000) == 0x1F000000 && vf_ready(t)) {                                   /* FMADD FMSUB FNMADD FNMSUB */
        int a = vc_src(t, rn, dbl), b = vc_src(t, rm, dbl), c = vc_src(t, BITS(i, 14, 10), dbl), d = vc_new(t);
        vf_fma(t, i, (uint8_t)(0xB8 | (BIT(i, 15) != BIT(i, 21)) << 2 | BIT(i, 21) << 1), dbl, true, VC_XMM(d), VC_XMM(a), VC_XMM(b), VC_XMM(c), VF_NAN | VF_TINY);
        vc_put(t, rd, d, dbl);
        return true;
    }
    if ((i & 0xFF200C00) == 0x1E200C00) {                         /* FCSEL */
        const unsigned cond = BITS(i, 15, 12);
        if (cond < 14) fl_load(t);
        int s = vc_find(t, rm, dbl), q = vc_find(t, rn, dbl);
        if (s >= 0) x_sse_rr(&t->b, 0x66, 0x7E, dbl, VC_XMM(s), RAX); else x_mov_ld(&t->b, dbl ? 8 : 4, RAX, VR(rm));
        if (q >= 0) x_sse_rr(&t->b, 0x66, 0x7E, dbl, VC_XMM(q), RCX); else x_mov_ld(&t->b, dbl ? 8 : 4, RCX, VR(rn));
        if (cond < 14) x_cmov_rr(&t->b, a64_cond_to_xcc(cond), 1, RAX, RCX); else x_mov_rr(&t->b, 1, RAX, RCX);
        int d = vc_new(t);
        x_sse_rr(&t->b, 0x66, 0x6E, dbl, VC_XMM(d), RAX);
        vc_put(t, rd, d, dbl);
        return true;
    }
    if ((i & 0xFF207C00) == 0x1E204000) {
        unsigned op = BITS(i, 20, 15);
        if (op >= 8 && op != 12 && op != 13 && op <= 15 && vf_ready(t)) {                  /* FRINT N P M Z X I */
            static const uint8_t mode[8] = {8, 10, 9, 11, 0, 0, 4, 12};
            int a = vc_src(t, rn, dbl), d = vc_new(t);
            vf_begin(t, dbl, false, 1, (int[]){VC_XMM(a)});
            x_sse3a_rri(&t->b, dbl ? 0x09 : 0x08, VC_XMM(d), VC_XMM(a), mode[op - 8]);     /* zero above stays zero */
            vf_check(t, dbl, true, VC_XMM(d), VF_NAN);
            vf_end(t, i);
            vc_put(t, rd, d, dbl);
            return true;
        }
        if (op > 5 || ((op == 4 || op == 5) && (op == 4) == !dbl)) return false;
        int lo = t->vi[rn].lo, hi = t->vi[rn].hi, d;
        bool known = vi_known(t, rn, dbl);
        uint64_t dep = known ? t->vi[rn].dep : 0;
        if (op >= 3) fl_clobber(t);
        int a = vc_src(t, rn, dbl);
        if (op <= 2) {                                            /* FMOV FABS FNEG */
            d = vc_new(t);
            if (op) {
                x_mov_ri(&t->b, RAX, op == 1 ? (dbl ? 0x7fffffffffffffffull : 0x7fffffffu) : dbl ? 0x8000000000000000ull : 0x80000000u);
                x_sse_rr(&t->b, 0x66, 0x6E, 1, 0, RAX);
                x_vex_rrr(&t->b, 0, op == 1 ? 0x54 : 0x57, VC_XMM(d), VC_XMM(a), 0);
            } else x_sse_rr(&t->b, 0, 0x28, 0, VC_XMM(d), VC_XMM(a));
            vc_put(t, rd, d, dbl);
            if (known) { vi_set(t, rd, dbl, lo, hi); t->vi[rd].dep = dep; }
            return true;
        }
        if (vf_ready(t) && !(op != 3 && known && lo >= (op == 4 ? -126 : least) && hi < V_ANY)) {
            const bool narrow = op == 4;                          /* FSQRT, FCVT: only the narrower number can be tiny */
            vf_begin(t, dbl, narrow, 1, (int[]){VC_XMM(a)});
            d = vc_new(t);
            x_sse_rr(&t->b, 0x66, 0xEF, 0, VC_XMM(d), VC_XMM(d));
            x_sse_rr(&t->b, pfx, op == 3 ? 0x51 : 0x5A, 0, VC_XMM(d), VC_XMM(a));
            vf_check(t, op == 3 ? dbl : op == 5, true, VC_XMM(d), narrow ? VF_NAN | VF_TINY : VF_NAN);
            vf_end(t, i);
            vc_put(t, rd, d, op == 3 ? dbl : op == 5);
            return true;
        }
        if (op == 3) {                                            /* FSQRT: a negative number gives a NaN */
            nj += vi_check(t, rn, a, dbl, least, 0, &j[nj]);
            dep = t->vi[rn].dep;
            d = vc_new(t);
            x_sse_rr(&t->b, 0x66, 0xEF, 0, VC_XMM(d), VC_XMM(d));
            x_sse_rr(&t->b, pfx, 0x51, 0, VC_XMM(d), VC_XMM(a));
            x_sse_rr(&t->b, dbl ? 0x66 : 0, 0x2E, 0, VC_XMM(d), VC_XMM(d));
            j[nj++] = x_jcc32(&t->b, XCC_P);
            vc_put(t, rd, d, dbl);
            vi_set(t, rd, dbl, least / 2 - 1, V_ANY);
        } else {                                                  /* FCVT */
            nj += vi_check(t, rn, a, dbl, op == 4 ? -126 : least, 0, &j[nj]);
            lo = t->vi[rn].lo, hi = t->vi[rn].hi, dep = t->vi[rn].dep;
            if (hi < V_ANY) vi_use(t, rn);
            d = vc_new(t);
            x_sse_rr(&t->b, 0x66, 0xEF, 0, VC_XMM(d), VC_XMM(d));
            x_sse_rr(&t->b, pfx, 0x5A, 0, VC_XMM(d), VC_XMM(a));
            if (hi == V_ANY) { x_sse_rr(&t->b, op == 5 ? 0x66 : 0, 0x2E, 0, VC_XMM(d), VC_XMM(d)); j[nj++] = x_jcc32(&t->b, XCC_P); }
            vc_put(t, rd, d, op == 5);
            vi_set(t, rd, op == 5, lo, op == 4 && hi + 1 >= 128 ? V_ANY : hi + (op == 4));
        }
        t->vi[rd].dep = dep | 1ull << t->nhelps;
        cold_helper(t, i, j, nj, xb_len(&t->b));
        return true;
    }
    if ((i & 0xFF20FC07) == 0x1E202000) {                         /* FCMP, FCMPE; with a register or 0.0 */
        int swap = 0, m = fcmp_branches(t, pc, &swap);
        if (!m) swap = 0;
        fl_clobber(t);
        int a = vc_src(t, rn, dbl), b = -1;
        const bool fast = vf_ready(t) && !(vi_known(t, rn, dbl) && (BIT(i, 3) || vi_known(t, rm, dbl)));     /* UCOMIS is right for every number */
        if (!fast) nj += vi_check(t, rn, a, dbl, least, 0, &j[nj]);
        if (!BIT(i, 3)) {
            b = vc_src(t, rm, dbl);
            if (!fast && rm != rn) nj += vi_check(t, rm, b, dbl, least, 0, &j[nj]);
        }
        if (fast) vf_begin(t, dbl, false, b < 0 || b == a ? 1 : 2, (int[]){VC_XMM(a), b < 0 ? 0 : VC_XMM(b)});
        size_t back = xb_len(&t->b);                              /* branches: compared again behind the interpreter */
        if (b < 0) x_sse_rr(&t->b, 0x66, 0xEF, 0, 0, 0);
        int xa = VC_XMM(a), xb = b < 0 ? 0 : VC_XMM(b);
        x_sse_rr(&t->b, dbl ? 0x66 : 0, BIT(i, 4) ? 0x2F : 0x2E, 0, swap ? xb : xa, swap ? xa : xb);
        t->in_eflags = t->dirty = false;
        t->fcmp_left = m;
        t->fcmp_idx = t->idx;
        if (!m) {                                                 /* NZCV itself is wanted */
            x_setcc(&t->b, XCC_P, RAX); x_setcc(&t->b, XCC_E, RCX); x_setcc(&t->b, XCC_B, RDX);
            x_movzx8_rr(&t->b, RAX, RAX); x_movzx8_rr(&t->b, RCX, RCX); x_movzx8_rr(&t->b, RDX, RDX);
            x_lea(&t->b, 0, RAX, xmi(RDX, RAX, 4, 0));
            x_lea(&t->b, 0, RAX, xmi(RAX, RCX, 2, 0));
            x_mov_ld(&t->b, 8, RAX, xmi(RBX, RAX, 8, CPU_OFF_FCMP));
            x_mov_st(&t->b, 8, FLAGS, RAX);
            back = xb_len(&t->b);
        }
        if (fast) vf_end(t, i);
        cold_helper(t, i, j, nj, back);
        return true;
    }
    if ((i & 0x7F3FFC00) == 0x1E220000) {                         /* SCVTF */
        int sf = BIT(i, 31), d = vc_new(t), x = VC_XMM(d);
        t->rc_on = true;
        int h = rc_src(t, RAX, rn, false);
        x_sse_rr(&t->b, 0x66, 0xEF, 0, x, x);
        x_sse_rr(&t->b, pfx, 0x2A, sf, x, h);
        vc_put(t, rd, d, dbl);
        vi_set(t, rd, dbl, 0, sf ? 63 : 31);
        return true;
    }
    if ((i & 0xFFBFFC00) == 0x1E230000) {                         /* UCVTF from Wn */
        int d = vc_new(t), x = VC_XMM(d);
        t->rc_on = true;
        ldx(t, RAX, rn, 0, false);
        x_sse_rr(&t->b, 0x66, 0xEF, 0, x, x);
        x_sse_rr(&t->b, pfx, 0x2A, 1, x, RAX);
        vc_put(t, rd, d, dbl);
        vi_set(t, rd, dbl, 0, 32);
        return true;
    }
    if ((i & 0x7F3FFC00) == 0x1E380000) {                         /* FCVTZS */
        int sf = BIT(i, 31);
        bool small = vi_finite(t, rn, dbl) && t->vi[rn].hi < (sf ? 63 : 31);
        if (small) vi_use(t, rn); else fl_clobber(t);
        int a = vc_src(t, rn, dbl);
        t->rc_on = true;
        int d = small ? rc_dst(t, rd, RAX, false) : RAX;
        x_sse_rr(&t->b, pfx, 0x2C, sf, d, VC_XMM(a));
        if (!small) {
            x_alu_ri(&t->b, XCMP, sf, RAX, 1);
            j[nj++] = x_jcc32(&t->b, XCC_O);                      /* out of range, or the lowest number */
            if (vi_known(t, rn, dbl)) vi_use(t, rn);
            else {                                                /* 0 from a denormal number */
                x_test_rr(&t->b, sf, RAX, RAX);
                size_t some = x_jcc8(&t->b, XCC_NE);
                size_t q[1];
                if (vi_check(t, rn, a, dbl, least, 0, q)) j[nj++] = q[0];
                t->vi[rn].width = 0;                              /* checked on this way only */
                x_mov_ri(&t->b, RAX, 0);
                x_patch8(&t->b, some, xb_len(&t->b));
            }
        }
        stx(t, rd, d, false);
        cold_helper(t, i, j, nj, xb_len(&t->b));
        return true;
    }
    if ((i & 0x7F3E0000) == 0x1E020000 && (BIT(i, 31) || BIT(i, 15))) {     /* SCVTF, UCVTF with fraction bits: scaled by a power of two, exactly */
        int sf = BIT(i, 31), uns = BIT(i, 16), n = 64 - (int)BITS(i, 15, 10);
        if (sf && uns) fl_clobber(t);
        int d = vc_new(t), x = VC_XMM(d), h = RAX;
        t->rc_on = true;
        if (uns) ldx(t, RAX, rn, sf, false); else h = rc_src(t, RAX, rn, false);
        if (sf && uns) { x_test_rr(&t->b, 1, RAX, RAX); j[nj++] = x_jcc32(&t->b, XCC_S); }
        x_sse_rr(&t->b, 0x66, 0xEF, 0, x, x);
        x_sse_rr(&t->b, pfx, 0x2A, sf || uns, x, h);
        x_mov_ri(&t->b, RAX, dbl ? (uint64_t)(1023 - n) << 52 : (uint64_t)(127 - n) << 23);
        x_sse_rr(&t->b, 0x66, 0x6E, 1, 0, RAX);
        x_sse_rr(&t->b, pfx, 0x59, 0, x, 0);
        vc_put(t, rd, d, dbl);
        vi_set(t, rd, dbl, -n, (sf ? 64 : 32) - n);
        t->vi[rd].dep = nj ? 1ull << t->nhelps : 0;
        cold_helper(t, i, j, nj, xb_len(&t->b));
        return true;
    }
    if ((i & 0x7F3F0000) == 0x1E180000 && (BIT(i, 31) || BIT(i, 15))) {     /* FCVTZS with fraction bits; numbers that cannot fit, and tiny ones, to the interpreter */
        int sf = BIT(i, 31), n = 64 - (int)BITS(i, 15, 10), top = (sf ? 63 : 31) - n;
        fl_clobber(t);
        int a = vc_src(t, rn, dbl);
        nj += vi_check(t, rn, a, dbl, dbl ? -1000 : -100, top ? top : -1, &j[nj]);     /* 0 would mean: no upper limit */
        t->rc_on = true;
        x_mov_ri(&t->b, RAX, dbl ? (uint64_t)(1023 + n) << 52 : (uint64_t)(127 + n) << 23);
        x_sse_rr(&t->b, 0x66, 0x6E, 1, 0, RAX);
        x_sse_rr(&t->b, pfx, 0x59, 0, 0, VC_XMM(a));
        x_sse_rr(&t->b, pfx, 0x2C, sf, RAX, 0);
        stx(t, rd, RAX, false);
        cold_helper(t, i, j, nj, xb_len(&t->b));
        return true;
    }
    if ((i & 0xFF201FE0) == 0x1E201000) {                         /* FMOV (immediate) */
        uint64_t imm8 = BITS(i, 20, 13), sgn = imm8 >> 7, b6 = (imm8 >> 6) & 1, frac = imm8 & 0x3f;
        x_mov_ri(&t->b, RAX, dbl ? sgn << 63 | (uint64_t)!b6 << 62 | (b6 ? 0xffull : 0) << 54 | frac << 48
                                 : sgn << 31 | (uint64_t)!b6 << 30 | (b6 ? 0x1full : 0) << 25 | frac << 19);
        int d = vc_new(t);
        x_sse_rr(&t->b, 0x66, 0x6E, 1, VC_XMM(d), RAX);
        vc_put(t, rd, d, dbl);
        vi_set(t, rd, dbl, -3, 4);
        return true;
    }
    if ((i & 0x7F3FFC00) == 0x1E260000 && BIT(i, 31) == dbl) {    /* FMOV Rd, Fn */
        t->rc_on = true;
        int s = vc_find(t, rn, dbl), d = rc_dst(t, rd, RAX, false);
        if (s >= 0) x_sse_rr(&t->b, 0x66, 0x7E, dbl, VC_XMM(s), d); else x_mov_ld(&t->b, dbl ? 8 : 4, d, VR(rn));
        stx(t, rd, d, false);
        return true;
    }
    if ((i & 0x7F3FFC00) == 0x1E270000 && BIT(i, 31) == dbl) {    /* FMOV Fd, Rn */
        t->rc_on = true;
        int h = rc_src(t, RAX, rn, false), d = vc_new(t);
        x_sse_rr(&t->b, 0x66, 0x6E, dbl, VC_XMM(d), h);
        vc_put(t, rd, d, dbl);
        return true;
    }
    return false;
}

/* does instruction i, translated elsewhere, leave xmm2 to xmm7 alone? The V registers it writes are dropped. */
static bool vc_keeps(tctx *t, uint32_t i)
{
    unsigned op0 = BITS(i, 28, 25), rt = BITS(i, 4, 0);
    if (op0 == 0x8 || op0 == 0x9 || op0 == 0x5 || op0 == 0xD || op0 == 0xA || op0 == 0xB) return true;
    if ((op0 & 5) == 4) {
        bool one = (i & 0x3A000000) == 0x38000000, pair = (i & 0x3A000000) == 0x28000000, lit = (i & 0x3B000000) == 0x18000000;
        if (!one && !pair && !lit) return (i & 0x3F000000) == 0x08000000 || (i & 0x3F200C00) == 0x19000000;
        if (BIT(i, 26) && (lit || BIT(i, 22))) { vc_drop(t, rt); if (pair) vc_drop(t, BITS(i, 14, 10)); }
        return true;
    }
    if ((i & 0x5E000000) != 0x1E000000 || BITS(i, 23, 22) > 1) return false;
    if ((i & 0xFF20FC07) == 0x1E202000) return true;                                    /* FCMP */
    if ((i & 0xFF200C00) == 0x1E200C00 || (i & 0x7F3FFC00) == 0x1E230000) { vc_drop(t, rt); return true; }     /* FCSEL, UCVTF */
    return (i & 0xFFFFFC00) == 0x1E7E0000;                                              /* FJCVTZS */
}
