/* LOCAL ADDITION (part of jit.c): vector instructions the translator used to leave to the interpreter, one call for each. Which ones
 * matter was asked of the code of whole apps (scripts/coverage.py): the widening multiply by one element of video filters, the averages
 * of motion compensation, shifts by a register with rounding and saturation, conversions with fraction bits, CRC-32.
 * None of them uses a V register kept in xmm2 to xmm7 (vc_keeps says so), so every xmm register is free here.
 */
/* one element of xmm x in all its lanes */
static void vbroadcast(tctx *t, int x, unsigned size, unsigned idx)
{
    if (size == 1) {
        if (idx >= 4) x_sse_shift_ri(&t->b, 0x73, 3, x, 8);
        x_sse_rri(&t->b, 0xF2, 0x70, x, x, (uint8_t)(0x55 * (idx & 3)));
        P(0x6C, x, x);
    } else x_sse_rri(&t->b, 0x66, 0x70, x, x, (uint8_t)(0x55 * idx));
}

/* SMULL SMLAL SMLSL, UMULL UMLAL UMLSL (and the forms for the upper half), by element */
static bool t_simd_long_indexed(tctx *t, uint32_t i)
{
    unsigned Q = BIT(i, 30), U = BIT(i, 29), size = BITS(i, 23, 22), op = BITS(i, 15, 12), rd = BITS(i, 4, 0);
    unsigned rm = BITS(i, 19, 16), idx = BIT(i, 11) << 1 | BIT(i, 21);
    if ((op != 2 && op != 6 && op != 10) || (size != 1 && size != 2)) return false;
    if (size == 1) idx = idx << 1 | BIT(i, 20); else rm |= BIT(i, 20) << 4;
    vld(t, 0, BITS(i, 9, 5)); vld(t, 1, rm);
    vbroadcast(t, 1, size, idx);
    if (size == 1) {
        P(0x6F, 2, 0); P(0xD5, 2, 1); P(U ? 0xE4 : 0xE5, 0, 1);  /* the lower and the upper halves of the products */
        P(Q ? 0x69 : 0x61, 2, 0); P(0x6F, 0, 2);
    } else {
        x_sse_rri(&t->b, 0x66, 0x70, 0, 0, Q ? 0xFA : 0x50);
        if (U) P(0xF4, 0, 1); else P38(0x28, 0, 1);
    }
    if (op != 10) {
        vld(t, 1, rd); P(op == 2 ? padd[size + 1] : psub[size + 1], 1, 0);
        vst(t, rd, 1, 1);
    } else vst(t, rd, 0, 1);
    return true;
}

/* SHADD UHADD, SRHADD URHADD, SHSUB UHSUB: half of the sum or difference, no bit lost: bit by bit, a + b = 2 (a & b) + (a ^ b) =
 * 2 (a | b) - (a ^ b) and a - b = (a ^ b) - 2 (~a & b), whatever the weight of the top bit */
static bool t_simd_halving(tctx *t, unsigned op, unsigned rd, unsigned rn, unsigned rm, unsigned size, unsigned Q, unsigned U)
{
    vld(t, 0, rn); vld(t, 1, rm);
    if (op == 2 && U && size < 2) P(size ? 0xE3 : 0xE0, 0, 1);     /* pavgw, pavgb */
    else {
        P(0x6F, 2, 0); P(0xEF, 2, 1);
        P(op == 0 ? 0xDB : op == 2 ? 0xEB : 0xDF, 0, 1);
        if (size) x_sse_shift_ri(&t->b, size == 1 ? 0x71 : 0x72, U ? 2 : 4, 2, 1);
        else {
            x_sse_shift_ri(&t->b, 0x71, 2, 2, 1);
            vconst(t, 3, 0x7f7f7f7f7f7f7f7full, true); P(0xDB, 2, 3);
            if (!U) { vconst(t, 3, 0x4040404040404040ull, true); P(0xEF, 2, 3); P(psub[0], 2, 3); }
        }
        if (op == 0) P(padd[size], 0, 2);
        else if (op == 2) P(psub[size], 0, 2);
        else { P(psub[size], 2, 0); P(0x6F, 0, 2); }
    }
    vst(t, rd, 0, (int)Q);
    return true;
}

/* SSHL USHL, SRSHL URSHL and, for halves and words, SQSHL UQSHL, SQRSHL UQRSHL: every lane by its own count, the signed lowest byte of
 * the lane of Vm (or -1 - rm for all: SQSHL, UQSHL and, su, SQSHLU by an immediate); a negative one shifts right. Done in 32-bit lanes: the shifts of AVX2 give 0 (or the sign) for a count above 31, also
 * for a negative one read as a large one. For a saturating shift to the left a half stands in the upper part of the word. */
static bool t_simd_register_shifts(tctx *t, unsigned op, unsigned rd, unsigned rn, int rm, unsigned size, unsigned Q, unsigned U, bool su)
{
    const bool sat = op & 1, round = op & 2;
    if (size == 3 || (sat && !size) || !(t->cpu & HAO_CPU_AVX2)) return false;
    enum { SLL = 0x47, SRL = 0x45, SRA = 0x46 };
    const int right = U ? SRL : SRA, groups = size == 2 ? 1 : (size ? 1 : 2) << Q;
    vld(t, 0, rn);
    if (rm >= 0) vld(t, 1, (unsigned)rm); else vconst(t, 1, (uint64_t)(-1 - rm) * (size == 2 ? 0x0000000100000001ull : size ? 0x0001000100010001ull : 0x0101010101010101ull), true);
    if (!Q) { x_sse_rr(&t->b, 0xF3, 0x7E, 0, 0, 0); x_sse_rr(&t->b, 0xF3, 0x7E, 0, 1, 1); }     /* unused lanes: 0 by 0 */
    if (sat) vzero(t, 8);
    if (su) { P(pcmpgt[size], 8, 0); P(0x6F, 2, 8); P(0xDF, 2, 0); P(0x6F, 0, 2); }                /* a number below zero: 0, and saturated */
    if (round) { vones(t, 12); x_sse_shift_ri(&t->b, 0x72, 2, 12, 31); }                           /* 1 in every lane */
    for (int g = 0; g < groups; g++) {
        P(0x6F, 2, 0); P(0x6F, 3, 1);
        if (size < 2) {
            if (g) { x_sse_shift_ri(&t->b, 0x73, 3, 2, (uint8_t)((size ? 8 : 4) * g)); x_sse_shift_ri(&t->b, 0x73, 3, 3, (uint8_t)((size ? 8 : 4) * g)); }
            P38((size ? 0x23 : 0x21) + (U ? 0x10 : 0), 2, 2);      /* pmov[sz]x{wd,bd} */
            P38(size ? 0x33 : 0x31, 3, 3);
        }
        x_sse_shift_ri(&t->b, 0x72, 6, 3, 24); x_sse_shift_ri(&t->b, 0x72, 4, 3, 24);
        /* xmm4: to the left */
        if (!sat) x_vex38_rrr(&t->b, SLL, 4, 2, 3);
        else {
            P(0x6F, 5, 2);
            if (size == 1) x_sse_shift_ri(&t->b, 0x72, 6, 5, 16);
            x_vex38_rrr(&t->b, SLL, 4, 5, 3);
            x_vex38_rrr(&t->b, right, 6, 4, 3);
            P(0x76, 6, 5);                                          /* comes back the same: it fits */
            if (U) vones(t, 7);
            else { P(0x6F, 7, 5); x_sse_shift_ri(&t->b, 0x72, 4, 7, 31); vones(t, 9); x_sse_shift_ri(&t->b, 0x72, 2, 9, 1); P(0xEF, 7, 9); }
            P(0xDB, 4, 6); P(0x6F, 9, 6); P(0xDF, 9, 7); P(0xEB, 4, 9);
            P(0x6F, 9, 3); x_sse_shift_ri(&t->b, 0x72, 4, 9, 31); P(0xEB, 6, 9); vones(t, 9); P(0xDF, 6, 9); P(0xEB, 8, 6);   /* did not fit, and was shifted left */
            if (size == 1) x_sse_shift_ri(&t->b, 0x72, U ? 2 : 4, 4, 16);
        }
        /* xmm10: to the right */
        vzero(t, 11); P(0xFA, 11, 3);
        x_vex38_rrr(&t->b, right, 10, 2, 11);
        if (round) {                                                /* plus the last bit that fell out */
            vones(t, 11); P(0xEF, 11, 3);                            /* ~count: one place less */
            x_vex38_rrr(&t->b, right, 11, 2, 11); P(0xDB, 11, 12); P(0xFE, 10, 11);
        }
        x_sse_shift_ri(&t->b, 0x72, 4, 3, 31);
        P(0xDB, 10, 3); P(0xDF, 3, 4); P(0xEB, 3, 10);
        if (size < 2) {
            vconst(t, 9, size ? 0x0000ffff0000ffffull : 0x000000ff000000ffull, true); P(0xDB, 3, 9);
        }
        if (groups == 1) { if (size < 2) P38(0x2B, 3, 3); }
        else if (!(g & 1)) P(0x6F, 14, 3);
        else { P38(0x2B, 14, 3); P(0x6F, g == 1 ? 13 : 3, 14); if (g == 1) P(0x6F, 3, 14); else P(0x67, 13, 3); }
    }
    if (!size && groups == 2) P(0x67, 3, 3);
    else if (!size) P(0x6F, 3, 13);
    if (sat) { P(0x6F, 2, 3); vset_qc(t, 8); P(0x6F, 3, 2); }
    vst(t, rd, 3, (int)Q);
    return true;
}

/* USQADD: an unsigned number plus a signed one, saturated; bytes and halves */
static bool t_simd_usqadd(tctx *t, unsigned rd, unsigned rn, unsigned size, unsigned Q)
{
    if (size > 1) return false;
    vld(t, 0, rd); vld(t, 1, rn);
    P(0x6F, 2, 0); P(padd[size], 2, 1);                             /* what it is without saturation */
    vzero(t, 3); P(pcmpgt[size], 3, 1);                             /* below zero */
    P38(size ? 0x1D : 0x1C, 1, 1);                                  /* its size: up to 80, 8000 as an unsigned number */
    P(0x6F, 4, 3); P(0xDF, 4, 1); P(0xDB, 3, 1);
    P(size ? 0xDD : 0xDC, 0, 4); P(size ? 0xD9 : 0xD8, 0, 3);
    P(pcmpeq[size], 2, 0); vnot(t, 2, 4);
    if (!Q) x_sse_rr(&t->b, 0xF3, 0x7E, 0, 2, 2);
    vset_qc(t, 2);
    vst(t, rd, 0, (int)Q);
    return true;
}

/* FMAX FMIN, FMAXNM FMINNM of two doubles; as t_vfp32 does it for singles */
static void t_vfp_minmax64(tctx *t, bool max, uint32_t i, uint64_t pc)
{
    vld(t, 0, BITS(i, 9, 5)); vld(t, 1, BITS(i, 20, 16));
    vfp_constants64(t); vzero(t, 4); vfp_special64(t, 0); vfp_special64(t, 1);
    x_sse_rr(&t->b, 0x66, 0xD7, 0, RCX, 4);
    size_t decline = jrcxnz32(t);
    P(0x6F, 2, 0); P(max ? 0x5F : 0x5D, 2, 1);
    P(0x6F, 3, 0); P(0xEB, 3, 1); P(0xDB, 3, 10); P38(0x29, 3, 12);  /* both zero: x & y, x | y */
    P(0x6F, 8, 0); P(max ? 0xDB : 0xEB, 8, 1);
    P(0xDB, 8, 3); P(0xDF, 3, 2); P(0xEB, 3, 8);
    vst(t, BITS(i, 4, 0), 3, 1);
    size_t done = x_jmp32(&t->b);
    x_patch32(&t->b, decline, xb_len(&t->b)); helper_keep_flags(t, i, pc);
    x_patch32(&t->b, done, xb_len(&t->b));
}

/* SCVTF UCVTF, FCVTZS with fraction bits, .2S and .4S: the scaling by a power of two is exact. Numbers that Intel converts otherwise
 * (an unsigned one with its top bit set, a tiny one, one out of range or a NaN) go to the interpreter. */
static bool t_simd_fixed(tctx *t, uint32_t i, uint64_t pc)
{
    unsigned Q = BIT(i, 30), U = BIT(i, 29), op = BITS(i, 15, 11), rd = BITS(i, 4, 0), rn = BITS(i, 9, 5);
    if (BITS(i, 22, 21) != 1 || (op != 0x1C && (op != 0x1F || U))) return false;
    const unsigned n = 64 - BITS(i, 22, 16);
    size_t slow = 0;
    vld(t, 0, rn);
    if (!Q) x_sse_rr(&t->b, 0xF3, 0x7E, 0, 0, 0);
    if (op == 0x1C) {
        if (U) { x_sse_rr(&t->b, 0, 0x50, 0, RCX, 0); slow = jrcxnz32(t); }
        x_sse_rr(&t->b, 0, 0x5B, 0, 0, 0);
        vconst(t, 1, (uint64_t)(127 - n) << 23 | (uint64_t)(127 - n) << 55, true);
        x_sse_rr(&t->b, 0, 0x59, 0, 0, 1);
    } else {
        vones(t, 1); x_sse_shift_ri(&t->b, 0x72, 2, 1, 1); P(0xDB, 1, 0);                      /* sizes */
        const uint64_t top = (uint64_t)(127 + 31 - n) << 23, least = 0x00800000;
        P(0x6F, 2, 1); vconst(t, 3, (top - 1) << 32 | (top - 1), true); P(0x66, 2, 3);           /* 2^31 or more once scaled, infinite, a NaN */
        vconst(t, 3, least << 32 | least, true); P(0x66, 3, 1);
        vzero(t, 4); P(0x76, 4, 1); P(0xDF, 4, 3); P(0xEB, 2, 4);                              /* tiny, not zero */
        x_sse_rr(&t->b, 0x66, 0xD7, 0, RCX, 2);
        slow = jrcxnz32(t);
        vconst(t, 1, (uint64_t)(127 + n) << 23 | (uint64_t)(127 + n) << 55, true);
        x_sse_rr(&t->b, 0, 0x59, 0, 0, 1);
        x_sse_rr(&t->b, 0xF3, 0x5B, 0, 0, 0);
    }
    vst(t, rd, 0, (int)Q);
    if (!slow) return true;
    size_t done = x_jmp32(&t->b);
    x_patch32(&t->b, slow, xb_len(&t->b)); helper_keep_flags(t, i, pc);
    x_patch32(&t->b, done, xb_len(&t->b));
    return true;
}

/* CRC32B/H/W/X, the polynomial of zip and PNG (Intel's own instruction has the other one): the remainder by two carry-less
 * multiplications, with the inverse of the polynomial modulo x^64 and with the polynomial, both reflected */
static bool t_crc32(tctx *t, unsigned rd, unsigned rn, unsigned rm, unsigned log)
{
    if (!(t->cpu & HAO_CPU_PCLMUL)) return false;
    fl_clobber(t);                                                  /* first: it works in rax */
    ldx(t, RAX, rn, 0, false);
    ldx(t, RCX, rm, log == 3, false);
    if (log < 2) x_mov_rr(&t->b, 0, RDX, RAX);
    x_alu_rr(&t->b, XXOR, 1, RAX, RCX);
    if (log < 3) x_shift_ri(&t->b, XSHL, 1, RAX, (uint8_t)(64 - (8 << log)));
    x_sse_rr(&t->b, 0x66, 0x6E, 1, 0, RAX);
    x_mov_ri(&t->b, RAX, 0xb4e5b025f7011641ull); x_sse_rr(&t->b, 0x66, 0x6E, 1, 1, RAX);
    x_sse3a_rri(&t->b, 0x44, 0, 1, 0);
    x_mov_ri(&t->b, RAX, 0x1db710641ull); x_sse_rr(&t->b, 0x66, 0x6E, 1, 1, RAX);
    x_sse3a_rri(&t->b, 0x44, 0, 1, 0);
    x_sse_shift_ri(&t->b, 0x73, 3, 0, 8);
    x_sse_rr(&t->b, 0x66, 0x7E, 0, 0, RAX);
    if (log < 2) { x_shift_ri(&t->b, XSHR, 0, RDX, (uint8_t)(8 << log)); x_alu_rr(&t->b, XXOR, 0, RAX, RDX); }
    stx(t, rd, RAX, false);
    return true;
}
