// The x87 operations (docs/spec/x87-ops.md), libx87's and reCK2's, one case per
// rule. Every expected value was produced by the x87 unit of an Intel CPU, not
// by a library.

#include "reck2/x87/ops.hpp"
#include "reck2/x87/trans.hpp"

#include "test.hpp"

#include <cstdint>

using namespace reck2::x87;

namespace {

constexpr std::uint64_t T = std::uint64_t{1} << 63;

// sig * 2^(e - 63), e unbiased.
F80 f(int e, std::uint64_t sig, bool negative = false) {
    return {sig, static_cast<std::uint16_t>((negative ? 0x8000 : 0) | (0x3FFF + e))};
}

constexpr F80 One{T, 0x3FFF};
constexpr F80 Zero{0, 0};
constexpr F80 Indefinite{0xC000000000000000, 0xFFFF};
constexpr F80 Inf{T, 0x7FFF};
constexpr F80 NegZero{0, 0x8000};

const x87_ctx_t P24 = x87_ctx_make(X87_PREC_24, X87_ROUND_NEAREST);
const x87_ctx_t P53 = x87_ctx_make(X87_PREC_53, X87_ROUND_NEAREST);
const x87_ctx_t P64 = x87_ctx_make(X87_PREC_64, X87_ROUND_NEAREST);

bool operator==(F80 a, F80 b) { return a.sig == b.sig && a.se == b.se; }

// One transcendental instruction through the C interface: the result, and
// the condition codes in cc.
F80 un(std::uint16_t (*op)(reck2_x87_f80, reck2_x87_f80*), F80 x, std::uint16_t& cc) {
    reck2_x87_f80 r;
    cc = op(to_c(x), &r);
    return from_c(r);
}
F80 bin(std::uint16_t (*op)(reck2_x87_f80, reck2_x87_f80, reck2_x87_f80*), F80 a, F80 b, std::uint16_t& cc) {
    reck2_x87_f80 r;
    cc = op(to_c(a), to_c(b), &r);
    return from_c(r);
}

constexpr F80 HalfPi{0xC90FDAA22168C235, 0x3FFF};

}  // namespace

int main() {
    reck2::test::Suite suite;

    suite.run("arithmetic rounds to nearest even at the precision", [](reck2::test::Suite& t) {
        RECK2_CHECK(t, x87_add(P24, One, f(-24, T)) == One);
        RECK2_CHECK(t, x87_add(P24, f(0, T | 1ull << 40), f(-24, T)) == f(0, 0x8000020000000000));
        RECK2_CHECK(t, x87_add(P53, One, f(-53, T)) == One);
        RECK2_CHECK(t, x87_add(P64, f(0, T | 1), f(-64, T)) == f(0, T | 2));
        // A gap of 65: only the bit shifted out past the window decides the result.
        RECK2_CHECK(t, x87_sub(P64, One, f(-65, T | 1)) == f(-1, ~0ull));
        RECK2_CHECK(t, x87_div(P53, One, f(1, 3ull << 62)) == f(-2, 0xAAAAAAAAAAAAA800));
        RECK2_CHECK(t, x87_sqrt(P24, f(1, T)) == f(0, 0xB504F30000000000));
        RECK2_CHECK(t, x87_sqrt(P64, f(1, T)) == f(0, 0xB504F333F9DE6484));
        // The root of (1 + 2^-24)^2 is an exact tie at 24 bits.
        RECK2_CHECK(t, x87_sqrt(P24, f(0, T | 1ull << 40 | 1ull << 15)) == One);
        // Adding zero still rounds.
        RECK2_CHECK(t, x87_add(P24, f(0, 0xFFFFFF7FFFFFFFFF), Zero) == f(0, 0xFFFFFF0000000000));
    });

    suite.run("the exponent keeps 15 bits at every precision", [](reck2::test::Suite& t) {
        const F80 flt_min = ld_f32(0x00800000);
        RECK2_CHECK(t, x87_mul(P24, flt_min, flt_min) == f(-252, T));
        RECK2_CHECK(t, x87_mul(P24, F80{~0ull, 0x7FFE}, f(1, T)) == Inf);
        // Below the smallest normal the result is denormalized, then rounded
        // at the same bit as a normal 24-bit result.
        RECK2_CHECK(t, x87_mul(P24, F80{T, 1}, f(-3, 0xFFFFFF8000000001)) == (F80{0x2000000000000000, 0}));
    });

    suite.run("zeros, infinities and invalid operations", [](reck2::test::Suite& t) {
        const F80 x = f(3, 0x9234567890ABCDEF);
        RECK2_CHECK(t, x87_sub(P64, x, x) == Zero);
        RECK2_CHECK(t, x87_add(P64, NegZero, NegZero) == NegZero);
        RECK2_CHECK(t, x87_sub(P64, Inf, Inf) == Indefinite);
        RECK2_CHECK(t, x87_mul(P64, Zero, Inf) == Indefinite);
        RECK2_CHECK(t, x87_div(P64, Zero, Zero) == Indefinite);
        RECK2_CHECK(t, x87_div(P64, x87_neg(One), Zero) == x87_neg(Inf));
        RECK2_CHECK(t, x87_sqrt(P64, NegZero) == NegZero);
        RECK2_CHECK(t, x87_sqrt(P64, x87_neg(One)) == Indefinite);
    });

    suite.run("which NaN an operation returns", [](reck2::test::Suite& t) {
        const F80 snan{0x8000000000000001, 0x7FFF};
        const F80 qnan{0xC000000000000005, 0x7FFF};
        RECK2_CHECK(t, x87_add(P64, qnan, snan) == qnan);
        RECK2_CHECK(t, x87_add(P64, qnan, F80{0xC000000000000009, 0x7FFF}) == (F80{0xC000000000000009, 0x7FFF}));
        RECK2_CHECK(t, x87_add(P64, x87_neg(qnan), qnan) == qnan);  // equal significands: the positive one
        RECK2_CHECK(t, x87_add(P64, snan, One) == (F80{0xC000000000000001, 0x7FFF}));
        RECK2_CHECK(t, ld_f32(0x7F800001) == (F80{0xC000010000000000, 0x7FFF}));
        // fadd m32/m64: the memory sNaN loses to the register's qNaN, whatever the significands.
        RECK2_CHECK(t, x87_add(P64, x87_neg(Indefinite), arg_f32(0x7FBFFFFF)) == x87_neg(Indefinite));
        RECK2_CHECK(t, x87_add(P64, x87_neg(Indefinite), arg_f64(0x7FF7FFFFFFFFFFFF)) == x87_neg(Indefinite));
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

    suite.run("round_int and compare", [](reck2::test::Suite& t) {
        RECK2_CHECK(t, x87_round_int(P64, f(1, 5ull << 61)) == f(1, T));                 // 2.5 -> 2
        RECK2_CHECK(t, x87_round_int(P64, f(-2, 0x9999999999999999, true)) == NegZero);  // -0.3 -> -0
        RECK2_CHECK(t, x87_compare(Zero, NegZero) == X87_EQUAL);
        RECK2_CHECK(t, x87_compare(F80{1, 0}, Zero) == X87_GREATER);
        RECK2_CHECK(t, x87_compare(x87_neg(Inf), f(0, T, true)) == X87_LESS);
        RECK2_CHECK(t, x87_compare(One, F80{0xC000000000000000, 0x7FFF}) == X87_UNORDERED);
    });

    suite.run("fsin, fcos, fsincos and fptan", [](reck2::test::Suite& t) {
        std::uint16_t cc = 0;
        RECK2_CHECK(t, un(reck2_x87_fsin, One, cc) == f(-1, 0xD76AA47848677021) && cc == RECK2_X87_C1);
        // |x| >= 2^63: the operand stays, C2 set.
        RECK2_CHECK(t, un(reck2_x87_fsin, f(63, T), cc) == f(63, T) && cc == RECK2_X87_C2);
        reck2_x87_f80 a;
        reck2_x87_f80 b;
        cc = reck2_x87_fsincos(to_c(One), &a, &b);
        RECK2_CHECK(t, from_c(a) == f(-1, 0xD76AA47848677021) && from_c(b) == f(-1, 0x8A51407DA8345C92) && cc == RECK2_X87_C1);
        // The closing divide rounds once: this tan lands next to a 64-bit midpoint.
        cc = reck2_x87_fptan(to_c(f(-29, 0x87292CC157B86427)), &a, &b);
        RECK2_CHECK(t, from_c(a) == f(-29, 0x87292CC157B86433) && from_c(b) == One && cc == 0);
        // The closing add rounds once (Bochs 0126c82): cos(2^-32 (1 + 2^-63)) is
        // just below 1 - 2^-65, which a 113-bit sum would round onto.
        RECK2_CHECK(t, un(reck2_x87_fcos, f(-32, T | 1), cc) == f(-1, ~0ull) && cc == 0);
    });

    suite.run("fpatan, fyl2x, fyl2xp1 and f2xm1", [](reck2::test::Suite& t) {
        std::uint16_t cc = 0;
        RECK2_CHECK(t, bin(reck2_x87_fpatan, One, x87_neg(One), cc) == f(1, 0x96CBE3F9990E91A8) && cc == RECK2_X87_C1);  // 3 pi / 4
        RECK2_CHECK(t, bin(reck2_x87_fyl2x, x87_ln2(P64), f(3, 0xA000000000000000), cc) == f(1, 0x935D8DDDAAA8AC17) && cc == 0);  // ln 10
        RECK2_CHECK(t, bin(reck2_x87_fyl2xp1, One, f(-4, T), cc) == f(-4, 0xB31FB7D64898B3E6) && cc == 0);
        // At pi/4 the reduction x - c needs 58 bits (at 1/2 it is short): this pins the forced 80 bits.
        RECK2_CHECK(t, un(reck2_x87_f2xm1, f(-1, 0xC90FDAA22168C235), cc) == f(-1, 0xB93BBF8582E12BD7) && cc == 0);
    });

    suite.run("fprem, fprem1 and x87_scale", [](reck2::test::Suite& t) {
        std::uint16_t cc = 0;
        const F80 fourteen = f(3, 0xE000000000000000);
        // C0, C3, C1 are the low quotient bits: 8 chopped, 9 to nearest.
        RECK2_CHECK(t, bin(reck2_x87_fprem, fourteen, HalfPi, cc) == f(0, 0xB7812AEEF4B9EE58) && cc == 0);
        RECK2_CHECK(t, bin(reck2_x87_fprem1, fourteen, HalfPi, cc) == f(-3, 0x8C757D9965769EE8, true) && cc == RECK2_X87_C1);
        // An exponent gap of 64 or more: a partial remainder, C2 set.
        RECK2_CHECK(t, bin(reck2_x87_fprem, f(81, T | 1), HalfPi, cc) == f(30, 0x8501067D19D21F60) && cc == RECK2_X87_C2);
        RECK2_CHECK(t, x87_scale(P64, f(0, 3ull << 62), x87_from_i32(5)) == f(5, 3ull << 62));
        RECK2_CHECK(t, x87_scale(P64, f(0, 3ull << 62 | 1), f(0, 3ull << 62, true)) == f(-1, 3ull << 62 | 1));  // 2^trunc(-1.5)
    });

    suite.run("msvcrt _CIacos around fpatan", [](reck2::test::Suite& t) {
        const F80 half = f(-1, T);
        // The root at the precision, then the exit's binary64 rounding.
        RECK2_CHECK(t, ci_acos(X87_PREC_24, half, fpatan) == f(0, 0x860A91B0BB01D000));
        RECK2_CHECK(t, ci_acos(X87_PREC_64, half, fpatan) == f(0, 0x860A91C16B9B3000));
        // Stored constants, classified on the binary64 copy of the argument.
        RECK2_CHECK(t, ci_acos(X87_PREC_24, x87_neg(One), fpatan) == f(1, 0xC90FDAA22168C000));
        RECK2_CHECK(t, ci_acos(X87_PREC_53, x87_neg(One), fpatan) == x87_pi(P53));
        RECK2_CHECK(t, ci_acos(X87_PREC_64, f(-1, ~0ull), fpatan) == Zero);
        RECK2_CHECK(t, ci_acos(X87_PREC_64, F80{0xC000000000000123, 0x7FFF}, fpatan) == (F80{T | 1ull << 62, 0x7FFF}));
        RECK2_CHECK(t, ci_acos(X87_PREC_64, f(1, T), fpatan) == Indefinite);
    });

    return suite.finish();
}
