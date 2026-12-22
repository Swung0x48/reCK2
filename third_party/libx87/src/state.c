/* state.c -- Stateful x87_state_t (accumulated exception flags, optional x86-32
 * hardware execution, Win32 ST0 returns) and hardware control-word helpers.
 */
#include "ext80_internal.h"

#include <assert.h>
#include <fenv.h>

/* ── Hardware x87 control-word utilities ────────────────────────────────── */

#if !defined(_M_IX86) && !defined(__i386__)
static uint16_t x87_soft_cw_from_fenv(void)
{
    unsigned rounding = 0u;
    switch (fegetround()) {
#ifdef FE_DOWNWARD
    case FE_DOWNWARD: rounding = 1u; break;
#endif
#ifdef FE_UPWARD
    case FE_UPWARD: rounding = 2u; break;
#endif
#ifdef FE_TOWARDZERO
    case FE_TOWARDZERO: rounding = 3u; break;
#endif
    default: break;
    }
    return (uint16_t)((rounding << 10) | 0x037fu);
}
#endif

uint16_t x87_hw_read_cw(void)
{
#if defined(_MSC_VER) && defined(_M_IX86)
    uint16_t cw;
    __asm fnstcw cw
    return cw;
#elif defined(__i386__)
    uint16_t cw;
    __asm__ __volatile__("fnstcw %0" : "=m"(cw));
    return cw;
#else
    return x87_soft_cw_from_fenv();
#endif
}

static void x87_hw_set_precision(uint16_t cw, uint16_t precision)
{
    if ((cw & 0x0300u) == precision) return;
#if defined(_MSC_VER) && defined(_M_IX86)
    const uint16_t selected = (uint16_t)((cw & 0xfcffu) | precision);
    __asm fldcw selected
#elif defined(__i386__)
    const uint16_t selected = (uint16_t)((cw & 0xfcffu) | precision);
    __asm__ __volatile__("fldcw %0" : : "m"(selected));
#else
    (void)precision;
#endif
}

uint16_t x87_hw_enter_extended(void)
{
    const uint16_t cw = x87_hw_read_cw();
    x87_hw_set_precision(cw, 0x0300u);
    return (uint16_t)(cw & 0x0300u);
}

void x87_hw_leave_extended(uint16_t saved_precision)
{
    x87_hw_set_precision(x87_hw_read_cw(), saved_precision);
}

/* ── x87_state_t lifecycle & flags ──────────────────────────────────────── */

void x87_state_init(x87_state_t *st, x87_prec_t prec, x87_round_t round)
{
    x87_state_init_native(st, prec, round, false, false);
}

void x87_state_init_native(x87_state_t *st, x87_prec_t prec, x87_round_t round,
                           bool native_arithmetic, bool native_transcendental)
{
    assert(prec == X87_PREC_24 || prec == X87_PREC_53 || prec == X87_PREC_64);
    assert(round >= X87_ROUND_NEAREST && round <= X87_ROUND_TO_ZERO);
    st->ctx = x87_ctx_make(prec, round);
    st->flags = 0u;
    st->fast_inexact = false;
    st->native_arithmetic = native_arithmetic;
    st->native_transcendental = native_transcendental;
}

void x87_state_set_precision(x87_state_t *st, x87_prec_t prec)
{
    assert(prec == X87_PREC_24 || prec == X87_PREC_53 || prec == X87_PREC_64);
    st->ctx = x87_ctx_make(prec, (x87_round_t)st->ctx.round);
}

void x87_state_set_rounding(x87_state_t *st, x87_round_t round)
{
    assert(round >= X87_ROUND_NEAREST && round <= X87_ROUND_TO_ZERO);
    st->ctx = x87_ctx_make((x87_prec_t)st->ctx.prec, round);
}

unsigned x87_state_get_exceptions(const x87_state_t *st)
{
    return (st->flags & 0x3fu) | (st->fast_inexact ? (unsigned)X87_EXC_INEXACT : 0u);
}

void x87_state_clear_exceptions(x87_state_t *st)
{
    st->flags = 0u;
    st->fast_inexact = false;
}

void x87_state_raise_exceptions(x87_state_t *st, unsigned flags)
{
    st->flags |= (flags & 0x3fu);
}

/* ── Conversions & Win32 ST0 transport ──────────────────────────────────── */

x87_float80_t x87_state_load_f32_slow(x87_state_t *st, float v)
{
    return x87_from_f32_f(v, &st->flags);
}

x87_float80_t x87_state_load_f64_slow(x87_state_t *st, double v)
{
    return x87_from_f64_f(v, &st->flags);
}

x87_float80_t x87_state_load_i32(x87_state_t *st, int32_t v)
{
    (void)st;
    return x87_from_i32(v);
}

float x87_state_store_f32_slow(x87_state_t *st, x87_float80_t a)
{
    return x87_to_f32_f(st->ctx, a, &st->flags);
}

double x87_state_store_f64_slow(x87_state_t *st, x87_float80_t a)
{
    return x87_to_f64_f(st->ctx, a, &st->flags);
}

#if defined(_MSC_VER) && defined(_M_IX86)
/* A C return under /fp:strict rounds ST(0) to the declared scalar type.
 * Load the ten-byte prefix of the by-value argument directly and return
 * without a C epilogue. The cdecl stack starts with the return address
 * and the state pointer, followed by the significand and sign/exponent. */
#include <stddef.h>
typedef char x87_check_st0_layout[offsetof(x87_float80_t, sig) == 0 &&
                                 offsetof(x87_float80_t, se) == 8 ? 1 : -1];

#pragma warning(push)
#pragma warning(disable: 4100)
__declspec(naked) float __cdecl x87_state_return_f32(x87_state_t *st, x87_float80_t a)
{
    __asm {
        fld tbyte ptr [esp+8]
        ret
    }
}

__declspec(naked) double __cdecl x87_state_return_f64(x87_state_t *st, x87_float80_t a)
{
    __asm {
        fld tbyte ptr [esp+8]
        ret
    }
}
#pragma warning(pop)
#else
float x87_state_return_f32(x87_state_t *st, x87_float80_t a)
{
    return x87_state_store_f32(st, a);
}

double x87_state_return_f64(x87_state_t *st, x87_float80_t a)
{
    return x87_state_store_f64(st, a);
}
#endif

/* ── Core arithmetic & transcendentals ──────────────────────────────────── */

x87_float80_t x87_state_add_slow(x87_state_t *st, x87_float80_t a, x87_float80_t b, unsigned neg_b)
{
    return x87_add_f(st->ctx, a, b, neg_b, &st->flags);
}

x87_float80_t x87_state_mul_slow(x87_state_t *st, x87_float80_t a, x87_float80_t b)
{
    return x87_mul_f(st->ctx, a, b, &st->flags);
}

x87_float80_t x87_state_div_slow(x87_state_t *st, x87_float80_t a, x87_float80_t b)
{
    return x87_div_f(st->ctx, a, b, &st->flags);
}

x87_float80_t x87_state_sqrt_slow(x87_state_t *st, x87_float80_t a)
{
    return x87_sqrt_f(st->ctx, a, &st->flags);
}

x87_rel_t x87_state_compare(x87_state_t *st, x87_float80_t a, x87_float80_t b, bool quiet)
{
    return x87_compare_f(a, b, quiet, &st->flags);
}

x87_float80_t x87_state_round_int(x87_state_t *st, x87_float80_t a)
{
#if defined(_M_IX86) || defined(__i386__)
    if (st->native_arithmetic && x87_state_use_native(st)) return x87_native_round_int(a);
#endif
    return x87_round_int_f(st->ctx, a, &st->flags);
}

x87_float80_t x87_state_scale(x87_state_t *st, x87_float80_t a, x87_float80_t exp_val)
{
#if defined(_M_IX86) || defined(__i386__)
    if (st->native_arithmetic && x87_state_use_native(st)) return x87_native_scale(a, exp_val);
#endif
    return x87_scale_f(st->ctx, a, exp_val, &st->flags);
}

x87_float80_t x87_state_ln2(const x87_state_t *st)   { return x87_ln2(st->ctx); }
x87_float80_t x87_state_log2e(const x87_state_t *st) { return x87_log2e(st->ctx); }
x87_float80_t x87_state_pi(const x87_state_t *st)    { return x87_pi(st->ctx); }
x87_float80_t x87_state_l2t(const x87_state_t *st)   { return x87_l2t(st->ctx); }
x87_float80_t x87_state_lg2(const x87_state_t *st)   { return x87_lg2(st->ctx); }

x87_float80_t x87_state_sin(x87_state_t *st, x87_float80_t a, bool *out_of_range)
{
#if defined(_M_IX86) || defined(__i386__)
    if (st->native_transcendental && x87_state_use_native(st)) {
        const unsigned exponent = a.se & 0x7fffu;
        if (out_of_range) {
            *out_of_range = exponent >= (0x3fffu + 63u) && exponent < 0x7fffu && (a.sig >> 63) != 0u;
        }
        return x87_native_sin(a);
    }
#endif
    return x87_sin_f(st->ctx, a, out_of_range, &st->flags);
}

x87_float80_t x87_state_cos(x87_state_t *st, x87_float80_t a, bool *out_of_range)
{
#if defined(_M_IX86) || defined(__i386__)
    if (st->native_transcendental && x87_state_use_native(st)) {
        const unsigned exponent = a.se & 0x7fffu;
        if (out_of_range) {
            *out_of_range = exponent >= (0x3fffu + 63u) && exponent < 0x7fffu && (a.sig >> 63) != 0u;
        }
        return x87_native_cos(a);
    }
#endif
    return x87_cos_f(st->ctx, a, out_of_range, &st->flags);
}

x87_float80_t x87_state_tan(x87_state_t *st, x87_float80_t a, bool *out_of_range)
{
    return x87_tan_f(st->ctx, a, out_of_range, &st->flags);
}

x87_float80_t x87_state_atan2(x87_state_t *st, x87_float80_t y, x87_float80_t x)
{
#if defined(_M_IX86) || defined(__i386__)
    if (st->native_transcendental && x87_state_use_native(st)) return x87_native_atan2(y, x);
#endif
    return x87_atan2_f(st->ctx, y, x, &st->flags);
}

x87_float80_t x87_state_f2xm1(x87_state_t *st, x87_float80_t a)
{
#if defined(_M_IX86) || defined(__i386__)
    if (st->native_transcendental && x87_state_use_native(st)) return x87_native_f2xm1(a);
#endif
    return x87_f2xm1_f(st->ctx, a, &st->flags);
}

x87_float80_t x87_state_fyl2x(x87_state_t *st, x87_float80_t x, x87_float80_t y)
{
#if defined(_M_IX86) || defined(__i386__)
    if (st->native_transcendental && x87_state_use_native(st)) return x87_native_fyl2x(x, y);
#endif
    return x87_fyl2x_f(st->ctx, x, y, &st->flags);
}
