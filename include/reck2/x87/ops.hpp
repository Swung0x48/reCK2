#pragma once

// What reCK2 adds to libx87 (third_party/libx87), the software model of the
// x87 unit. Arithmetic, float loads and stores, comparison and rounding are
// libx87's own functions, called directly with an x87_ctx_t (precision
// control, round to nearest). Here are the operations it does not have. The
// closed operation set and its rules are in docs/spec/x87-ops.md.
//
// float and double cross this interface as their IEEE bit patterns, so a
// signalling NaN stays one.

#include <libx87/x87.h>

#include <bit>
#include <cstdint>

namespace reck2::x87 {

// An x87 register or 80-bit memory value: the significand with its explicit
// integer bit, and the sign (bit 15) above the 15-bit biased exponent.
using F80 = x87_float80_t;

// fld m32/m64: exact. A signalling NaN is quieted.
inline F80 ld_f32(std::uint32_t bits) { return x87_from_f32(std::bit_cast<float>(bits)); }
inline F80 ld_f64(std::uint64_t bits) { return x87_from_f64(std::bit_cast<double>(bits)); }

// The m32/m64 operand of fadd, fsub, fmul, fdiv (and fsubr, fdivr): as ld_f32
// and ld_f64, except that a signalling NaN stays signalling, because the
// hardware's NaN choice still sees it so (measured). Only as an operand of
// that one arithmetic operation, never kept as a register value.
inline constexpr std::uint64_t QuietBit = std::uint64_t{1} << 62;
inline F80 arg_f32(std::uint32_t bits) {
    F80 x = ld_f32(bits);
    if ((bits & 0x7FC00000) == 0x7F800000) x.sig &= ~QuietBit;
    return x;
}
inline F80 arg_f64(std::uint64_t bits) {
    F80 x = ld_f64(bits);
    if ((bits & 0x7FF8000000000000) == 0x7FF0000000000000) x.sig &= ~QuietBit;
    return x;
}

// fst/fstp m32/m64, rounded to nearest.
inline std::uint32_t st_f32(F80 x) { return std::bit_cast<std::uint32_t>(x87_to_f32(x87_ctx_default(), x)); }
inline std::uint64_t st_f64(F80 x) { return std::bit_cast<std::uint64_t>(x87_to_f64(x87_ctx_default(), x)); }

// fist/fistp m16/m32, fistp m64, rounded to nearest. Out of range or a NaN
// gives the integer indefinite (the most negative value).
std::int16_t st_i16(F80 x);
std::int32_t st_i32(F80 x);
std::int64_t st_i64(F80 x);

// msvcrt _ftol: fistp m64 with rounding toward zero. A C (int) cast keeps the
// low 32 bits, so a value of 2^31 or more wraps instead of saturating.
std::int64_t ftol(F80 x);

// The fpatan instruction: the arctangent of y / x in the quadrant of (x, y),
// independent of the precision. It comes from the shared library of the
// transcendentals (x87::fpatan in trans.hpp, spec section 7); a function here
// that needs it takes it as a parameter, so this library does not link that one.
using Fpatan = F80 (*)(F80 y, F80 x);

// msvcrt _CIacos (VxMath's import, the x87 path) under the caller's precision.
F80 ci_acos(x87_prec_t pc, F80 x, Fpatan fpatan);

}  // namespace reck2::x87
