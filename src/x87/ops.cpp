#include "reck2/x87/ops.hpp"

// The rules each function follows are in docs/spec/x87-ops.md; the hardware
// harness (outside the repository) is the judge of every one of them.

namespace reck2::x87 {
namespace {

// fist/fistp of `bits` width: frndint, then the integer it holds.
std::int64_t to_integer(F80 x, x87_round_t round, int bits) {
    x = x87_round_int(x87_ctx_make(X87_PREC_64, round), x);
    const int exp = (x.se & 0x7FFF) - 0x3FFF;
    // Too large, an infinity or a NaN; the most negative integer itself is the same value.
    if (exp >= bits - 1) return INT64_MIN >> (64 - bits);
    if (exp < 0) return 0;
    const auto magnitude = static_cast<std::int64_t>(x.sig >> (63 - exp));
    return (x.se & 0x8000) != 0 ? -magnitude : magnitude;
}

}  // namespace

std::int16_t st_i16(F80 x) { return static_cast<std::int16_t>(to_integer(x, X87_ROUND_NEAREST, 16)); }
std::int32_t st_i32(F80 x) { return static_cast<std::int32_t>(to_integer(x, X87_ROUND_NEAREST, 32)); }
std::int64_t st_i64(F80 x) { return to_integer(x, X87_ROUND_NEAREST, 64); }
std::int64_t ftol(F80 x) { return to_integer(x, X87_ROUND_TO_ZERO, 64); }

F80 ci_acos(x87_prec_t pc, F80 x, Fpatan fpatan) {
    // msvcrt classifies the binary64 copy of its argument and computes with
    // the 80-bit one. +0 and pi are stored constants; a NaN comes back as
    // its binary64 copy, the indefinite for everything else outside [-1, 1].
    const x87_ctx_t ctx = x87_ctx_make(pc, X87_ROUND_NEAREST);
    const F80 one = x87_from_f32(1.0f);
    const std::uint64_t d = st_f64(x);
    const auto exp = static_cast<std::int32_t>(d >> 52 & 0x7FF);
    const bool fraction = (d << 12) != 0;
    F80 result;
    if (exp < 0x3FF) {
        result = fpatan(x87_sqrt(ctx, x87_mul(ctx, x87_add(ctx, one, x), x87_sub(ctx, one, x))), x);
    } else if (exp == 0x3FF && !fraction) {
        if ((d >> 63) == 0) return x87_from_bits(0, 0);
        result = x87_pi(ctx);
    } else {
        constexpr std::uint64_t Indefinite = 0xFFF8000000000000;
        return ld_f64(exp == 0x7FF && fraction ? d : Indefinite);
    }
    // Its exit stores an inexact result as a double and reloads it, unless
    // the control word is the default one, 53-bit nearest.
    return pc == X87_PREC_53 ? result : ld_f64(st_f64(result));
}

}  // namespace reck2::x87
