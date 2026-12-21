// The x87 operations (docs/spec/x87-ops.md), one case per rule. Every expected
// value was produced by the x87 unit of an Intel CPU, not by the library.

#include "reck2/x87/ops.hpp"

#include "test.hpp"

#include <cstdint>

using namespace reck2::x87;

namespace {

constexpr std::uint64_t T = std::uint64_t{1} << 63;

// sig * 2^(e - 63), e unbiased.
F80 f(int e, std::uint64_t sig, bool negative = false) {
    return {sig, static_cast<std::uint16_t>((negative ? 0x8000 : 0) | (0x3FFF + e))};
}

constexpr F80 Indefinite{0xC000000000000000, 0xFFFF};
constexpr F80 Inf{T, 0x7FFF};
constexpr F80 NegZero{0, 0x8000};

// fpatan as the hardware computed it for the operands ci_acos(0.5) passes at
// PC24 and PC64 (the root of (1 + x)(1 - x) rounded at the precision).
F80 fpatan_of_half(F80 y, F80 x) {
    const F80 half = f(-1, T);
    if (x == half && y == f(-1, 0xDDB3D70000000000)) return f(0, 0x860A91B0BB01D377);
    if (x == half && y == f(-1, 0xDDB3D742C265539E)) return f(0, 0x860A91C16B9B2C23);
    return Zero;
}

}  // namespace

int main() {
    reck2::test::Suite suite;

    suite.run("arithmetic rounds to nearest even at the precision", [](reck2::test::Suite& t) {
        RECK2_CHECK(t, add(Precision::P24, One, f(-24, T)) == One);
        RECK2_CHECK(t, add(Precision::P24, f(0, T | 1ull << 40), f(-24, T)) == f(0, 0x8000020000000000));
        RECK2_CHECK(t, add(Precision::P53, One, f(-53, T)) == One);
        RECK2_CHECK(t, add(Precision::P64, f(0, T | 1), f(-64, T)) == f(0, T | 2));
        // A gap of 65: only the bit shifted out past the window decides the result.
        RECK2_CHECK(t, sub(Precision::P64, One, f(-65, T | 1)) == f(-1, ~0ull));
        RECK2_CHECK(t, div(Precision::P53, One, f(1, 3ull << 62)) == f(-2, 0xAAAAAAAAAAAAA800));
        RECK2_CHECK(t, sqrt(Precision::P24, f(1, T)) == f(0, 0xB504F30000000000));
        RECK2_CHECK(t, sqrt(Precision::P64, f(1, T)) == f(0, 0xB504F333F9DE6484));
        // The root of (1 + 2^-24)^2 is an exact tie at 24 bits.
        RECK2_CHECK(t, sqrt(Precision::P24, f(0, T | 1ull << 40 | 1ull << 15)) == One);
        // Adding zero still rounds.
        RECK2_CHECK(t, add(Precision::P24, f(0, 0xFFFFFF7FFFFFFFFF), Zero) == f(0, 0xFFFFFF0000000000));
    });

    suite.run("the exponent keeps 15 bits at every precision", [](reck2::test::Suite& t) {
        const F80 flt_min = ld_f32(0x00800000);
        RECK2_CHECK(t, mul(Precision::P24, flt_min, flt_min) == f(-252, T));
        RECK2_CHECK(t, mul(Precision::P24, F80{~0ull, 0x7FFE}, f(1, T)) == Inf);
        // Below the smallest normal the result is denormalized, then rounded
        // at the same bit as a normal 24-bit result.
        RECK2_CHECK(t, mul(Precision::P24, F80{T, 1}, f(-3, 0xFFFFFF8000000001)) == (F80{0x2000000000000000, 0}));
    });

    suite.run("zeros, infinities and invalid operations", [](reck2::test::Suite& t) {
        const F80 x = f(3, 0x9234567890ABCDEF);
        RECK2_CHECK(t, sub(Precision::P64, x, x) == Zero);
        RECK2_CHECK(t, add(Precision::P64, NegZero, NegZero) == NegZero);
        RECK2_CHECK(t, sub(Precision::P64, Inf, Inf) == Indefinite);
        RECK2_CHECK(t, mul(Precision::P64, Zero, Inf) == Indefinite);
        RECK2_CHECK(t, div(Precision::P64, Zero, Zero) == Indefinite);
        RECK2_CHECK(t, div(Precision::P64, neg(One), Zero) == neg(Inf));
        RECK2_CHECK(t, sqrt(Precision::P64, NegZero) == NegZero);
        RECK2_CHECK(t, sqrt(Precision::P64, neg(One)) == Indefinite);
    });

    suite.run("which NaN an operation returns", [](reck2::test::Suite& t) {
        const F80 snan{0x8000000000000001, 0x7FFF};
        const F80 qnan{0xC000000000000005, 0x7FFF};
        RECK2_CHECK(t, add(Precision::P64, qnan, snan) == qnan);
        RECK2_CHECK(t, add(Precision::P64, qnan, F80{0xC000000000000009, 0x7FFF}) == (F80{0xC000000000000009, 0x7FFF}));
        RECK2_CHECK(t, add(Precision::P64, neg(qnan), qnan) == qnan);  // equal significands: the positive one
        RECK2_CHECK(t, add(Precision::P64, snan, One) == (F80{0xC000000000000001, 0x7FFF}));
        RECK2_CHECK(t, ld_f32(0x7F800001) == (F80{0xC000010000000000, 0x7FFF}));
        // fadd m32/m64: the memory sNaN loses to the register's qNaN, whatever the significands.
        RECK2_CHECK(t, add(Precision::P64, neg(Indefinite), arg_f32(0x7FBFFFFF)) == neg(Indefinite));
        RECK2_CHECK(t, add(Precision::P64, neg(Indefinite), arg_f64(0x7FF7FFFFFFFFFFFF)) == neg(Indefinite));
    });

    suite.run("float stores round once, with the float's exponent range", [](reck2::test::Suite& t) {
        RECK2_CHECK(t, st_f32(f(0, T | 1ull << 39)) == 0x3F800000u);        // 1 + 2^-24: tie, even
        RECK2_CHECK(t, st_f32(f(127, 0xFFFFFF8000000000)) == 0x7F800000u);  // FLT_MAX + half an ulp
        RECK2_CHECK(t, st_f32(f(-150, T)) == 0u);                           // 2^-150: tie, to zero
        RECK2_CHECK(t, st_f32(f(-149, 3ull << 62)) == 2u);                  // 3 * 2^-150: tie, up
        RECK2_CHECK(t, st_f32(F80{0xC000000000000005, 0x7FFF}) == 0x7FC00000u);
        RECK2_CHECK(t, ld_f32(1) == f(-149, T));
    });

    suite.run("integer stores and ftol", [](reck2::test::Suite& t) {
        const F80 three_e9 = ld_f64(0x41E65A0BC0000000);
        RECK2_CHECK(t, st_i32(f(30, 0xFFFFFFFF80000000)) == INT32_MIN);  // 2147483647.5 rounds out of range
        RECK2_CHECK(t, st_i32(f(1, 0xB000000000000000, true)) == -3);    // -2.75
        RECK2_CHECK(t, st_i32(three_e9) == INT32_MIN);
        RECK2_CHECK(t, ftol(three_e9) == 3000000000);  // an (int) cast keeps the low 32 bits
        RECK2_CHECK(t, ftol(f(30, 0xFFFFFFFF80000000)) == 2147483647);
        RECK2_CHECK(t, ftol(f(1, 0xB000000000000000, true)) == -2);
        RECK2_CHECK(t, ftol(F80{0xC000000000000005, 0x7FFF}) == INT64_MIN);
    });

    suite.run("rndint and cmp", [](reck2::test::Suite& t) {
        RECK2_CHECK(t, rndint(f(1, 5ull << 61)) == f(1, T));                  // 2.5 -> 2
        RECK2_CHECK(t, rndint(f(-2, 0x9999999999999999, true)) == NegZero);   // -0.3 -> -0
        RECK2_CHECK(t, cmp(Zero, NegZero) == Relation::Equal);
        RECK2_CHECK(t, cmp(F80{1, 0}, Zero) == Relation::Greater);
        RECK2_CHECK(t, cmp(neg(Inf), f(0, T, true)) == Relation::Less);
        RECK2_CHECK(t, cmp(One, F80{0xC000000000000000, 0x7FFF}) == Relation::Unordered);
    });

    suite.run("msvcrt _CIacos around fpatan", [](reck2::test::Suite& t) {
        const F80 half = f(-1, T);
        // The root at the precision, then the exit's binary64 rounding.
        RECK2_CHECK(t, ci_acos(Precision::P24, half, fpatan_of_half) == f(0, 0x860A91B0BB01D000));
        RECK2_CHECK(t, ci_acos(Precision::P64, half, fpatan_of_half) == f(0, 0x860A91C16B9B3000));
        // Stored constants, classified on the binary64 copy of the argument.
        RECK2_CHECK(t, ci_acos(Precision::P24, neg(One), fpatan_of_half) == f(1, 0xC90FDAA22168C000));
        RECK2_CHECK(t, ci_acos(Precision::P53, neg(One), fpatan_of_half) == Pi);
        RECK2_CHECK(t, ci_acos(Precision::P64, f(-1, ~0ull), fpatan_of_half) == Zero);
        RECK2_CHECK(t, ci_acos(Precision::P64, F80{0xC000000000000123, 0x7FFF}, fpatan_of_half) == (F80{T | 1ull << 62, 0x7FFF}));
        RECK2_CHECK(t, ci_acos(Precision::P64, f(1, T), fpatan_of_half) == Indefinite);
    });

    return suite.finish();
}
