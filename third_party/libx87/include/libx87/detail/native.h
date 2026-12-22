/* libx87/detail/native.h -- Optional 32-bit x86 hardware x87 execution.
 *
 * Used by x87_state_t when native_arithmetic or native_transcendental is
 * enabled, the state is configured for 64-bit nearest-even rounding, and the
 * executing FPU control word currently matches (PC=64, RC=RN: (cw & 0x0f00) == 0x0300).
 *
 * x87_float80_t stores the 64-bit significand at offset 0 and the 16-bit
 * sign/exponent at offset 8, matching the x87 10-byte memory format so values
 * transfer directly with fld/fstp tbyte (MSVC) or 80-bit long double (GCC/Clang).
 */
#ifndef LIBX87_DETAIL_NATIVE_H
#define LIBX87_DETAIL_NATIVE_H

#if !(defined(_M_IX86) || defined(__i386__))
#error "libx87/detail/native.h requires a 32-bit x86 target"
#endif

#include <stdbool.h>
#include <string.h>

static inline bool x87_native_control_matches(void)
{
    unsigned short control;
#if defined(_MSC_VER)
    __asm fnstcw control
#else
    __asm__ __volatile__("fnstcw %0" : "=m"(control));
#endif
    return (control & 0x0f00u) == 0x0300u;
}

#if defined(_MSC_VER)

/* MSVC's x86 code generator can crash on "fstp tbyte ptr result"
 * when it assigns a 10-byte type to the padded C struct. Address the
 * destination through a register, as for the corresponding loads.
 * The indirect store is invisible to the optimizer. Read both fields
 * from volatile storage instead of returning a cached struct copy. */
#define X87_NATIVE_STORE_RESULT() \
    __asm { lea eax, result } \
    __asm { fstp tbyte ptr [eax] }

static inline x87_float80_t x87_native_load_f32(float value)
{
    volatile x87_float80_t result;
    __asm fld value
    X87_NATIVE_STORE_RESULT()
    return x87_from_bits(result.se, result.sig);
}

static inline x87_float80_t x87_native_load_f64(double value)
{
    volatile x87_float80_t result;
    __asm fld value
    X87_NATIVE_STORE_RESULT()
    return x87_from_bits(result.se, result.sig);
}

static inline float x87_native_store_f32(x87_float80_t value)
{
    float result;
    const x87_float80_t *source = &value;
    __asm mov eax, source
    __asm fld tbyte ptr [eax]
    __asm fstp result
    return result;
}

static inline double x87_native_store_f64(x87_float80_t value)
{
    double result;
    const x87_float80_t *source = &value;
    __asm mov eax, source
    __asm fld tbyte ptr [eax]
    __asm fstp result
    return result;
}

#define X87_NATIVE_LOAD_PAIR(FIRST, SECOND) \
    const x87_float80_t *first_src = &(FIRST), *second_src = &(SECOND); \
    __asm { mov eax, first_src } \
    __asm { fld tbyte ptr [eax] } \
    __asm { mov eax, second_src } \
    __asm { fld tbyte ptr [eax] }

static inline x87_float80_t x87_native_add(x87_float80_t first, x87_float80_t second)
{
    volatile x87_float80_t result;
    X87_NATIVE_LOAD_PAIR(first, second)
    __asm faddp st(1), st
    X87_NATIVE_STORE_RESULT()
    return x87_from_bits(result.se, result.sig);
}

static inline x87_float80_t x87_native_sub(x87_float80_t first, x87_float80_t second)
{
    volatile x87_float80_t result;
    X87_NATIVE_LOAD_PAIR(first, second)
    __asm fsubp st(1), st
    X87_NATIVE_STORE_RESULT()
    return x87_from_bits(result.se, result.sig);
}

static inline x87_float80_t x87_native_mul(x87_float80_t first, x87_float80_t second)
{
    volatile x87_float80_t result;
    X87_NATIVE_LOAD_PAIR(first, second)
    __asm fmulp st(1), st
    X87_NATIVE_STORE_RESULT()
    return x87_from_bits(result.se, result.sig);
}

static inline x87_float80_t x87_native_div(x87_float80_t first, x87_float80_t second)
{
    volatile x87_float80_t result;
    X87_NATIVE_LOAD_PAIR(first, second)
    __asm fdivp st(1), st
    X87_NATIVE_STORE_RESULT()
    return x87_from_bits(result.se, result.sig);
}

static inline x87_float80_t x87_native_atan2(x87_float80_t y, x87_float80_t x)
{
    volatile x87_float80_t result;
    X87_NATIVE_LOAD_PAIR(y, x)
    __asm fpatan
    X87_NATIVE_STORE_RESULT()
    return x87_from_bits(result.se, result.sig);
}

static inline x87_float80_t x87_native_fyl2x(x87_float80_t x, x87_float80_t y)
{
    volatile x87_float80_t result;
    X87_NATIVE_LOAD_PAIR(y, x)
    __asm fyl2x
    X87_NATIVE_STORE_RESULT()
    return x87_from_bits(result.se, result.sig);
}

static inline x87_float80_t x87_native_scale(x87_float80_t value, x87_float80_t exponent)
{
    volatile x87_float80_t result;
    X87_NATIVE_LOAD_PAIR(exponent, value)
    __asm fscale
    X87_NATIVE_STORE_RESULT()
    __asm fstp st(0)
    return x87_from_bits(result.se, result.sig);
}

#define X87_NATIVE_UNARY(NAME, INSTRUCTION) \
    static inline x87_float80_t NAME(x87_float80_t value) \
    { \
        volatile x87_float80_t result; \
        const x87_float80_t *source = &value; \
        __asm { mov eax, source } \
        __asm { fld tbyte ptr [eax] } \
        __asm { INSTRUCTION } \
        X87_NATIVE_STORE_RESULT() \
        return x87_from_bits(result.se, result.sig); \
    }

#else

static inline long double x87_native_in(x87_float80_t value)
{
    long double result = 0.0L;
    memcpy(&result, &value, 10);
    return result;
}

static inline x87_float80_t x87_native_out(long double value)
{
    x87_float80_t result;
    result.sig = 0u;
    result.se = 0u;
    memcpy(&result, &value, 10);
    return result;
}

static inline x87_float80_t x87_native_load_f32(float value)
{
    return x87_native_out((long double)value);
}

static inline x87_float80_t x87_native_load_f64(double value)
{
    return x87_native_out((long double)value);
}

static inline float x87_native_store_f32(x87_float80_t value)
{
    volatile float result = (float)x87_native_in(value);
    return result;
}

static inline double x87_native_store_f64(x87_float80_t value)
{
    volatile double result = (double)x87_native_in(value);
    return result;
}

static inline x87_float80_t x87_native_add(x87_float80_t first, x87_float80_t second)
{
    return x87_native_out(x87_native_in(first) + x87_native_in(second));
}

static inline x87_float80_t x87_native_sub(x87_float80_t first, x87_float80_t second)
{
    return x87_native_out(x87_native_in(first) - x87_native_in(second));
}

static inline x87_float80_t x87_native_mul(x87_float80_t first, x87_float80_t second)
{
    return x87_native_out(x87_native_in(first) * x87_native_in(second));
}

static inline x87_float80_t x87_native_div(x87_float80_t first, x87_float80_t second)
{
    return x87_native_out(x87_native_in(first) / x87_native_in(second));
}

static inline x87_float80_t x87_native_atan2(x87_float80_t y, x87_float80_t x)
{
    long double result;
    __asm__("fpatan" : "=t"(result) : "0"(x87_native_in(x)), "u"(x87_native_in(y)) : "st(1)");
    return x87_native_out(result);
}

static inline x87_float80_t x87_native_fyl2x(x87_float80_t x, x87_float80_t y)
{
    long double result;
    __asm__("fyl2x" : "=t"(result) : "0"(x87_native_in(x)), "u"(x87_native_in(y)) : "st(1)");
    return x87_native_out(result);
}

static inline x87_float80_t x87_native_scale(x87_float80_t value, x87_float80_t exponent)
{
    long double result;
    __asm__("fscale" : "=t"(result) : "0"(x87_native_in(value)), "u"(x87_native_in(exponent)));
    return x87_native_out(result);
}

#define X87_NATIVE_UNARY(NAME, INSTRUCTION) \
    static inline x87_float80_t NAME(x87_float80_t value) \
    { \
        long double operand = x87_native_in(value); \
        __asm__(#INSTRUCTION : "+t"(operand)); \
        return x87_native_out(operand); \
    }

#endif

X87_NATIVE_UNARY(x87_native_sqrt, fsqrt)
X87_NATIVE_UNARY(x87_native_round_int, frndint)
X87_NATIVE_UNARY(x87_native_sin, fsin)
X87_NATIVE_UNARY(x87_native_cos, fcos)
X87_NATIVE_UNARY(x87_native_f2xm1, f2xm1)

#undef X87_NATIVE_UNARY
#ifdef X87_NATIVE_LOAD_PAIR
#undef X87_NATIVE_LOAD_PAIR
#undef X87_NATIVE_STORE_RESULT
#endif

#endif /* LIBX87_DETAIL_NATIVE_H */
