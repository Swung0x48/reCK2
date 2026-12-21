#pragma once

// The x87 floating-point operations: a portable software model of the x87
// unit as the 2002 game ran it (round to nearest, every exception masked),
// bit for bit. The closed operation set, its rules and what is deferred are in
// docs/spec/x87-ops.md.
//
// Every operation is a plain function on values; nothing is global. The only
// state is the precision control, passed to the five operations it affects
// (and to ci_acos, which is made of them).
// float and double cross the interface as their IEEE bit patterns, so no host
// floating point touches a value (a signalling NaN stays one).

#include <cstdint>

namespace reck2::x87 {

// An x87 register or 80-bit memory value: the significand with its explicit
// integer bit, and the sign (bit 15) above the 15-bit biased exponent.
// Operations accept and return canonical encodings only (spec section 2).
struct F80 {
    std::uint64_t sig = 0;
    std::uint16_t se = 0;

    friend bool operator==(const F80&, const F80&) = default;
};

// The precision control field of the control word: significand bits kept by
// add, sub, mul, div and sqrt. The exponent keeps its 15 bits at every setting.
enum class Precision : std::uint8_t { P24, P53, P64 };

// The relation fcom, fucom and fcomi report. Which branch a site takes for each
// relation (test ah,5 / 0x41 / 0x44 ...) belongs to the site, not to cmp.
enum class Relation : std::uint8_t { Less, Equal, Greater, Unordered };

// Loads: exact (fld m32/m64, fild m16/m32/m64). A signalling NaN is quieted.
F80 ld_f32(std::uint32_t bits);
F80 ld_f64(std::uint64_t bits);
F80 ld_i16(std::int16_t value);
F80 ld_i32(std::int32_t value);
F80 ld_i64(std::int64_t value);

// The m32/m64 operand of fadd, fsub, fmul, fdiv (and fsubr, fdivr): as ld_f32
// and ld_f64, except that a signalling NaN stays signalling, because the
// hardware's NaN choice still sees it so (measured). Only as an operand of
// that one arithmetic operation, never kept as a register value.
F80 arg_f32(std::uint32_t bits);
F80 arg_f64(std::uint64_t bits);

// Stores: rounded to nearest in the destination format (fst/fstp m32/m64,
// fist/fistp m16/m32, fistp m64). An integer store out of range or of a NaN
// gives the integer indefinite (the most negative value).
std::uint32_t st_f32(F80 x);
std::uint64_t st_f64(F80 x);
std::int16_t st_i16(F80 x);
std::int32_t st_i32(F80 x);
std::int64_t st_i64(F80 x);

// msvcrt _ftol: fistp m64 with rounding toward zero. A C (int) cast keeps the
// low 32 bits, so a value of 2^31 or more wraps instead of saturating.
std::int64_t ftol(F80 x);

// Arithmetic, rounded to nearest at the given precision.
F80 add(Precision pc, F80 a, F80 b);
F80 sub(Precision pc, F80 a, F80 b);
F80 mul(Precision pc, F80 a, F80 b);
F80 div(Precision pc, F80 a, F80 b);
F80 sqrt(Precision pc, F80 x);

// Exact, independent of the precision.
F80 neg(F80 x);     // fchs
F80 abs(F80 x);     // fabs
F80 rndint(F80 x);  // frndint, to nearest even
Relation cmp(F80 a, F80 b);

// The fpatan instruction: the arctangent of y / x in the quadrant of (x, y),
// independent of the precision. It comes from the shared library of the
// transcendentals (x87::fpatan in trans.hpp, spec section 7); a function here
// that needs it takes it as a parameter, so this library links nothing else.
using Fpatan = F80 (*)(F80 y, F80 x);

// msvcrt _CIacos (VxMath's import, the x87 path) under the caller's precision.
F80 ci_acos(Precision pc, F80 x, Fpatan fpatan);

// fld1, fldz, fldpi, fldl2e, fldl2t, fldln2, fldlg2 under round to nearest.
inline constexpr F80 One{0x8000000000000000, 0x3FFF};
inline constexpr F80 Zero{0, 0};
inline constexpr F80 Pi{0xC90FDAA22168C235, 0x4000};
inline constexpr F80 Log2E{0xB8AA3B295C17F0BC, 0x3FFF};
inline constexpr F80 Log2Ten{0xD49A784BCD1B8AFE, 0x4000};
inline constexpr F80 Ln2{0xB17217F7D1CF79AC, 0x3FFE};
inline constexpr F80 Log10Two{0x9A209A84FBCFF799, 0x3FFD};

}  // namespace reck2::x87
