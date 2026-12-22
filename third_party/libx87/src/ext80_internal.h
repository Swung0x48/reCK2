/* ext80_internal.h -- Internal 128-bit helpers, classification, and flagged
 * core operations shared by ext80.c, trans.c, and state.c.
 */
#ifndef LIBX87_EXT80_INTERNAL_H
#define LIBX87_EXT80_INTERNAL_H

#include <libx87/x87.h>
#include <stddef.h>

#define X87_QBIT (UINT64_C(1) << 62)
#define X87_IBIT (UINT64_C(1) << 63)

#if defined(__GNUC__) || defined(__clang__)
#define X87_UNLIKELY(x) __builtin_expect(!!(x), 0)
#else
#define X87_UNLIKELY(x) (x)
#endif

/* ── Portable 128-bit unsigned arithmetic ───────────────────────────────── */

typedef struct x87_u128 {
    uint64_t hi;
    uint64_t lo;
} x87_u128_t;

#define U128_C(h, l) ((x87_u128_t){ UINT64_C(h), UINT64_C(l) })
#define U128_INIT(h, l) { UINT64_C(h), UINT64_C(l) }

static inline x87_u128_t u128_make(uint64_t hi, uint64_t lo)
{
    x87_u128_t r;
    r.hi = hi;
    r.lo = lo;
    return r;
}

static inline int x87_clz64(uint64_t v)
{
    return x87_fast_clz64(v);
}

static inline x87_u128_t u128_add(x87_u128_t a, x87_u128_t b)
{
    const uint64_t lo = a.lo + b.lo;
    const uint64_t hi = a.hi + b.hi + (uint64_t)(lo < a.lo);
    return u128_make(hi, lo);
}

static inline x87_u128_t u128_sub(x87_u128_t a, x87_u128_t b)
{
    const uint64_t lo = a.lo - b.lo;
    const uint64_t hi = a.hi - b.hi - (uint64_t)(a.lo < b.lo);
    return u128_make(hi, lo);
}

static inline bool u128_lt(x87_u128_t a, x87_u128_t b)
{
    return (a.hi < b.hi) || (a.hi == b.hi && a.lo < b.lo);
}

static inline bool u128_le(x87_u128_t a, x87_u128_t b)
{
    return (a.hi < b.hi) || (a.hi == b.hi && a.lo <= b.lo);
}

static inline x87_u128_t u128_mul64(uint64_t a, uint64_t b)
{
    const x87_fast_u128_t p = x87_fast_mul64(a, b);
    return u128_make(p.hi, p.lo);
}

static inline uint64_t u128_div64(uint64_t hi, uint64_t lo, uint64_t divisor, uint64_t *rem_out)
{
    return x87_fast_div128(hi, lo, divisor, rem_out);
}

static inline x87_u128_t u128_shr_jam(x87_u128_t v, int shift)
{
    if (shift <= 0) return v;
    const x87_fast_u128_t r = x87_fast_shr_jam(x87_fast_u128_make(v.hi, v.lo), shift);
    return u128_make(r.hi, r.lo);
}

static inline x87_u128_t u128_shl(x87_u128_t v, int shift)
{
    if (shift <= 0) return v;
    if (shift < 64) return u128_make((v.hi << shift) | (v.lo >> (64 - shift)), v.lo << shift);
    if (shift < 128) return u128_make(v.lo << (shift - 64), 0u);
    return u128_make(0u, 0u);
}

/* ── Flags & Classification ─────────────────────────────────────────────── */

static inline void x87_raise(unsigned *flags, unsigned bits)
{
    if (flags) *flags |= bits;
}

static inline x87_float80_t x87_default_nan(void)
{
    return x87_from_bits(0xffffu, UINT64_C(0xc000000000000000));
}

/* Intel x87 unsupported encodings: non-zero biased exponent with integer bit 0
 * (unnormals, pseudo-NaNs, pseudo-infinities, pseudo-zeros). */
static inline bool x87_is_unsupported(x87_float80_t a)
{
    return (a.se & 0x7fffu) != 0u && (a.sig & X87_IBIT) == 0u;
}

static inline bool x87_is_nan(x87_float80_t a)
{
    return (a.se & 0x7fffu) == 0x7fffu && (a.sig & X87_IBIT) != 0u && (a.sig & ~X87_IBIT) != 0u;
}

static inline bool x87_is_snan(x87_float80_t a)
{
    return (a.se & 0x7fffu) == 0x7fffu && (a.sig & (X87_IBIT | X87_QBIT)) == X87_IBIT &&
           (a.sig & ~(X87_IBIT | X87_QBIT)) != 0u;
}

static inline bool x87_is_inf(x87_float80_t a)
{
    return (a.se & 0x7fffu) == 0x7fffu && a.sig == X87_IBIT;
}

static inline bool x87_is_zero(x87_float80_t a)
{
    return (a.se & 0x7fffu) == 0u && a.sig == 0u;
}

static inline bool x87_is_denormal(x87_float80_t a)
{
    return (a.se & 0x7fffu) == 0u && a.sig != 0u;
}

static inline x87_float80_t x87_quiet_nan_f(x87_float80_t a, unsigned *flags)
{
    if (x87_is_snan(a)) x87_raise(flags, X87_EXC_INVALID);
    return x87_from_bits(a.se, a.sig | X87_IBIT | X87_QBIT);
}

/* 8086-SSE / SoftFloat3e 2-operand NaN propagation rule. */
static inline x87_float80_t x87_propagate_nan_f(x87_float80_t a, x87_float80_t b, unsigned *flags)
{
    const bool a_snan = x87_is_snan(a);
    const bool b_snan = x87_is_snan(b);
    const uint64_t a_quiet = a.sig | X87_IBIT | X87_QBIT;
    const uint64_t b_quiet = b.sig | X87_IBIT | X87_QBIT;

    if (a_snan || b_snan) {
        x87_raise(flags, X87_EXC_INVALID);
        if (a_snan) {
            if (!b_snan) {
                if (x87_is_nan(b)) return x87_from_bits(b.se, b_quiet);
                return x87_from_bits(a.se, a_quiet);
            }
        } else {
            if (x87_is_nan(a)) return x87_from_bits(a.se, a_quiet);
            return x87_from_bits(b.se, b_quiet);
        }
    }

    const uint16_t a_mag = (uint16_t)(a.se & 0x7fffu);
    const uint16_t b_mag = (uint16_t)(b.se & 0x7fffu);
    if (a_mag < b_mag) return x87_from_bits(b.se, b_quiet);
    if (b_mag < a_mag) return x87_from_bits(a.se, a_quiet);
    if (a.sig < b.sig) return x87_from_bits(b.se, b_quiet);
    if (b.sig < a.sig) return x87_from_bits(a.se, a_quiet);
    if (a.se < b.se) return x87_from_bits(a.se, a_quiet);
    return x87_from_bits(b.se, b_quiet);
}

/* Normalize finite non-zero ext80 into (exp_biased, sig) with bit 63 set.
 * Raises DENORMAL when exp == 0 (subnormal or pseudo-denormal). */
static inline void x87_norm_finite_f(x87_float80_t a, int *exp_out, uint64_t *sig_out,
                                     unsigned *flags)
{
    int exp = (int)(a.se & 0x7fffu);
    uint64_t sig = a.sig;
    if (exp == 0) {
        x87_raise(flags, X87_EXC_DENORMAL);
        exp = 1;
    }
    if ((sig & X87_IBIT) == 0u) {
        const int lz = x87_clz64(sig);
        sig <<= lz;
        exp -= lz;
    }
    *exp_out = exp;
    *sig_out = sig;
}

/* ── Internal flagged operations shared across translation units ────────── */

x87_float80_t x87_round_pack_f(x87_ctx_t ctx, uint32_t sign, int exp,
                               uint64_t sig, uint64_t rest, unsigned *flags);

x87_float80_t x87_from_f32_f(float v, unsigned *flags);
x87_float80_t x87_from_f64_f(double v, unsigned *flags);
float x87_to_f32_f(x87_ctx_t ctx, x87_float80_t a, unsigned *flags);
double x87_to_f64_f(x87_ctx_t ctx, x87_float80_t a, unsigned *flags);

x87_float80_t x87_add_f(x87_ctx_t ctx, x87_float80_t a, x87_float80_t b,
                        unsigned neg_b, unsigned *flags);
x87_float80_t x87_mul_f(x87_ctx_t ctx, x87_float80_t a, x87_float80_t b, unsigned *flags);
x87_float80_t x87_div_f(x87_ctx_t ctx, x87_float80_t a, x87_float80_t b, unsigned *flags);
x87_float80_t x87_sqrt_f(x87_ctx_t ctx, x87_float80_t a, unsigned *flags);
x87_rel_t x87_compare_f(x87_float80_t a, x87_float80_t b, bool quiet, unsigned *flags);
x87_float80_t x87_round_int_f(x87_ctx_t ctx, x87_float80_t a, unsigned *flags);
x87_float80_t x87_scale_f(x87_ctx_t ctx, x87_float80_t a, x87_float80_t exp_val, unsigned *flags);

x87_float80_t x87_sin_f(x87_ctx_t ctx, x87_float80_t a, bool *out_of_range, unsigned *flags);
x87_float80_t x87_cos_f(x87_ctx_t ctx, x87_float80_t a, bool *out_of_range, unsigned *flags);
x87_float80_t x87_tan_f(x87_ctx_t ctx, x87_float80_t a, bool *out_of_range, unsigned *flags);
x87_float80_t x87_atan2_f(x87_ctx_t ctx, x87_float80_t y, x87_float80_t x, unsigned *flags);
x87_float80_t x87_f2xm1_f(x87_ctx_t ctx, x87_float80_t a, unsigned *flags);
x87_float80_t x87_fyl2x_f(x87_ctx_t ctx, x87_float80_t x, x87_float80_t y, unsigned *flags);

#endif /* LIBX87_EXT80_INTERNAL_H */
