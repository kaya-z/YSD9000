/* SPDX-License-Identifier: MIT */
/* Copyright (c) 2026 YUKARI Semiconductor Devices */
/* sfptest - checks the soft floating point of the BASIC on the target against results made on the PC
 * (apps/sfp_vectors.h: the C float of the PC; see tests/mk09_test.py).  f_add, f_mul, f_div and f_from_long are the assembler versions (sfpa.s); the others are the C versions of sfp.h.
 * f_div and f_from_long are also compared with copies of the C versions (ref_div, ref_ltof) on random numbers */
#include "types.h"
#include "mklib.h"
#define SFP_ASM_AM              /* (f_add, f_mul, f_div and f_from_long from sfpa.s) */
#include "sfpm.h"
#include "sfp_vectors.h"

static u8 bad;

/* the C versions of sfp.h (the reference of sfpa.s) */
static f32 ref_div(f32 a, f32 b)
{
    int ea = F_EXP(a), eb = F_EXP(b), e, i;
    u32 ma, mb, r, q;
    u8 sign;
    if (!eb) { sfp_err = 2; return F_MAX; }
    if (!ea) return 0;
    sign = (u8)((a ^ b) >> 31);
    ma = F_MANT(a);
    mb = F_MANT(b);
    e = ea - eb + 127;
    r = ma;
    if (r < mb) { r <<= 1; e--; }
    q = 0;
    for (i = 0; i < 27; i++) {
        q <<= 1;
        if (r >= mb) { r -= mb; q |= 1; }
        r <<= 1;
    }
    if (r) q |= 1;
    return f_round(sign, e, q);
}

static f32 ref_ltof(s32 n)
{
    u32 m;
    int e = 150;
    u8 sign = 0, g;
    if (!n) return 0;
    if (n < 0) { sign = 1; m = (u32)(-n); } else m = (u32)n;
    if (m >= 0x1000000UL) {
        int sh = 0;
        u32 rem;
        while (shr32(m, sh) >= 0x1000000UL) sh++;
        rem = m & (shl32(1, sh) - 1);
        m = shr32(m, sh);
        e += sh;
        if (sh >= 3) g = (u8)(shr32(rem, sh - 3) | ((rem & (shl32(1, sh - 3) - 1)) != 0));
        else g = (u8)shl32(rem, 3 - sh);
        return f_round(sign, e, (m << 3) | g);
    }
    while (m < 0x800000UL) { m <<= 1; e--; }
    return f_round(sign, e, m << 3);
}

static u32 rs = 12345;
static u32 rnd32(void) { rs = rs * 1664525UL + 1013904223UL; return rs; }
static f32 rndf(void)                       /* a random number: all exponents that matter, mantissas with runs of 0 and 1 */
{
    u32 r = rnd32(), m = rnd32() & 0x7FFFFFUL;
    int e = 40 + (int)((r >> 8) % 175);
    u8 k = (u8)(r >> 20);
    if ((k & 7) == 0) m = 0;
    else if ((k & 7) == 1) m = 0x7FFFFFUL;
    else if ((k & 7) == 2) m &= 0xFFF000UL;
    if ((k & 15) == 3) return 0;
    return ((r & 1) ? F_SIGN : 0) | ((u32)e << 23) | m;
}

static void chk(const char *op, u16 i, f32 got, f32 want)
{
    if (got != want) {
        printf("%s %d: %x%x want %x%x\n", op, i, (u16)(got >> 16), (u16)got, (u16)(want >> 16), (u16)want);
        bad++;
    }
}

int main(int argc, char **argv)
{
    u16 i;
    char buf[20];
    f32 r;
    for (i = 0; i < NTV; i++) {
        const u32 *t = tv[i];
        sfp_err = 0; r = f_add(t[0], t[1]); if (sfp_err) r = 0xFFFFFFFFUL; chk("add", i, r, t[2]);
        sfp_err = 0; r = f_mul(t[0], t[1]); if (sfp_err) r = 0xFFFFFFFFUL; chk("mul", i, r, t[3]);
        sfp_err = 0; r = f_div(t[0], t[1]); if (sfp_err) r = 0xFFFFFFFFUL; chk("div", i, r, t[4]);
        chk("long", i, (u32)f_to_long(t[0]), t[5]);
        chk("ltof", i, f_from_long((s32)t[5]), t[6]);
        chk("int", i, f_int(t[0]), t[7]);
    }
    for (i = 0; i < 700; i++) {               /* random: the assembler against the C version */
        f32 a = rndf(), b = rndf();
        u32 r1 = rnd32();
        s32 n = (s32)rnd32() >> (r1 & 31);
        u8 e1, e2;
        sfp_err = 0; r = f_div(a, b); e1 = sfp_err;
        sfp_err = 0; { f32 w = ref_div(a, b); e2 = sfp_err; chk("rdiv", i, r, w); if (e1 != e2) { printf("rdiv %d: err %d want %d\n", i, e1, e2); bad++; } }
        chk("rltof", i, f_from_long(n), ref_ltof(n));
    }
    for (i = 0; i < 400; i++) {               /* f_add of nearly equal numbers (the difference is exact): a - b = d * 2^(e-150) */
        u32 r2 = rnd32();
        f32 a = rndf();
        u32 ma, mb;
        int ea = F_EXP(a);
        f32 b, want;
        s32 d;
        u16 sh = (u16)((r2 >> 3) % 16);                      /* how many low bits of b differ from a */
        if (!ea) continue;
        b = (a & ~(0x7FFFFFUL >> (23 - sh))) | (rnd32() & (0x7FFFFFUL >> (23 - sh)));
        b &= 0x7FFFFFFFUL; b |= a & F_SIGN;                  /* the same sign and exponent */
        if (sh == 0) b = a ^ (u32)(r2 & 1);                   /* differs in the lowest bit or not at all */
        ma = F_MANT(a); mb = F_MANT(b);
        d = (s32)ma - (s32)mb;
        if (a & F_SIGN) d = -d;
        sfp_err = 0;
        r = f_add(a, b ^ F_SIGN);                             /* a + (-b) */
        want = ref_ltof(d);
        if (d) {
            int ee = F_EXP(want) + ea - 150;
            if (ee <= 0) want = 0; else want = (want & ~0x7F800000UL) | ((u32)ee << 23);
        }
        chk("nearsub", i, r, want);
    }
    chk("ltof-min", 0, f_from_long((s32)0x80000000UL), ref_ltof((s32)0x80000000UL));
    chk("ltof-max", 0, f_from_long((s32)0x7FFFFFFFUL), ref_ltof((s32)0x7FFFFFFFUL));
    chk("ltof-one", 0, f_from_long(1), ref_ltof(1));
    chk("ltof-m1", 0, f_from_long(-1), ref_ltof(-1));
    f_format(0x40490FDBUL, buf);
    if (strcmp(buf, "3.14159")) { printf("format %s\n", buf); bad++; }
    printf(bad ? "sfp BAD %d\n" : "sfp ok\n", bad);
    if (argc > 1) {                                  /* sfptest b: the speed */
        u16 t0, t1, n;
        f32 x = 0x40490FDBUL, y = 0x3F9E0652UL, z = 0;
        t0 = mk_ticks(); while (mk_ticks() == t0) ; t0 = mk_ticks();
        for (n = 0; n < 500; n++) z = f_add(x, y);
        t1 = mk_ticks(); printf("add %u us\n", (u16)((t1 - t0) * 40));
        t0 = mk_ticks();
        for (n = 0; n < 500; n++) z = f_mul(x, y);
        t1 = mk_ticks(); printf("mul %u us\n", (u16)((t1 - t0) * 40));
        t0 = mk_ticks();
        for (n = 0; n < 100; n++) z = f_div(x, y);
        t1 = mk_ticks(); printf("div %u us\n", (u16)((t1 - t0) * 200));
        t0 = mk_ticks();
        for (n = 0; n < 100; n++) z = ref_div(x, y);
        t1 = mk_ticks(); printf("div (C) %u us\n", (u16)((t1 - t0) * 200));
        t0 = mk_ticks();
        for (n = 0; n < 100; n++) { f_parse("0.0458", &z); }
        t1 = mk_ticks(); printf("parse %u us\n", (u16)((t1 - t0) * 200));
        t0 = mk_ticks();
        for (n = 0; n < 500; n++) z = f_from_long(12345L);
        t1 = mk_ticks(); printf("ltof %u us\n", (u16)((t1 - t0) * 40));
        t0 = mk_ticks();
        for (n = 0; n < 500; n++) z = ref_ltof(12345L);
        t1 = mk_ticks(); printf("ltof (C) %u us\n", (u16)((t1 - t0) * 40));
        (void)z;
    }
    return bad != 0;
}
