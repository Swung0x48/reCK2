#include "reck2/x87/ops.hpp"

#include <bit>
#include <utility>

// The rules each function follows are in docs/spec/x87-ops.md; the hardware
// harness (outside the repository) is the judge of every one of them.

namespace reck2::x87 {
namespace {

constexpr std::uint64_t TopBit = std::uint64_t{1} << 63;
constexpr std::uint64_t QuietBit = std::uint64_t{1} << 62;
constexpr std::int32_t Bias = 0x3FFF;
constexpr std::int32_t MaxExp = 0x7FFF;

// The real indefinite: the NaN an invalid operation returns.
constexpr F80 Indefinite{0xC000000000000000, 0xFFFF};

// Significand bits below the kept ones, per precision control.
constexpr int DropBits[] = {40, 11, 0};

bool sign_of(F80 x) { return (x.se >> 15) != 0; }
std::int32_t exp_of(F80 x) { return x.se & 0x7FFF; }
bool is_nan(F80 x) { return exp_of(x) == MaxExp && (x.sig << 1) != 0; }
bool is_inf(F80 x) { return exp_of(x) == MaxExp && (x.sig << 1) == 0; }
bool is_zero(F80 x) { return exp_of(x) == 0 && x.sig == 0; }

F80 make(bool sign, std::int32_t exp, std::uint64_t sig) {
    return {sig, static_cast<std::uint16_t>((sign ? 0x8000 : 0) | exp)};
}
F80 zero(bool sign) { return make(sign, 0, 0); }
F80 inf(bool sign) { return make(sign, MaxExp, TopBit); }
F80 quiet(F80 x) { return {x.sig | QuietBit, x.se}; }

// A finite nonzero value, normalized: sig * 2^(exp - Bias - 63) with the top
// bit of sig set. A denormal gets an exponent below 1.
struct Num {
    bool sign;
    std::int32_t exp;
    std::uint64_t sig;
};

Num unpack(F80 x) {
    std::int32_t exp = exp_of(x);
    std::uint64_t sig = x.sig;
    if (exp == 0) {
        const int n = std::countl_zero(sig);
        sig <<= n;
        exp = 1 - n;
    }
    return {sign_of(x), exp, sig};
}

// m * 2^k exactly, m nonzero and k small enough to stay normal.
F80 scaled(bool sign, std::uint64_t m, std::int32_t k) {
    const int n = std::countl_zero(m);
    return make(sign, Bias + 63 - n + k, m << n);
}

// Shifts sig:extra right by n, folding every bit shifted out into the lowest
// bit of extra, so that rounding still sees that something was there.
void shift_right_jam(std::uint64_t& sig, std::uint64_t& extra, std::int32_t n) {
    if (n <= 0) return;
    if (n < 64) {
        extra = sig << (64 - n) | (extra != 0 ? 1 : 0);
        sig >>= n;
    } else if (n == 64) {
        extra = sig | (extra != 0 ? 1 : 0);
        sig = 0;
    } else if (n < 128) {
        extra = sig >> (n - 64) | ((sig << (128 - n) | extra) != 0 ? 1 : 0);
        sig = 0;
    } else {
        extra = (sig | extra) != 0 ? 1 : 0;
        sig = 0;
    }
}

// Rounds the positive value sig:extra * 2^(exp - 63) to nearest even, keeping
// the bits of sig above its lowest `drop` ones (sig normalized, exp biased in a
// format whose smallest normal exponent is 1). Below that exponent the value is
// first denormalized and then rounded at the same bit, as the x87 does with
// underflow masked. Returns the significand, top bit set iff the result is
// normal; exp becomes the result's exponent (0 for a denormal or zero).
std::uint64_t round_nearest(std::int32_t& exp, std::uint64_t sig, std::uint64_t extra, int drop) {
    if (exp < 1) {
        shift_right_jam(sig, extra, 1 - exp);
        exp = 0;
    }
    const std::uint64_t unit = std::uint64_t{1} << drop;
    const bool round = drop == 0 ? (extra >> 63) != 0 : ((sig >> (drop - 1)) & 1) != 0;
    const bool sticky = drop == 0 ? (extra << 1) != 0 : (extra != 0 || (sig & ((unit >> 1) - 1)) != 0);
    sig &= ~(unit - 1);
    if (round && (sticky || (sig & unit) != 0)) {
        sig += unit;
        if (sig == 0) {  // carried out of the top bit
            sig = TopBit;
            ++exp;
        } else if (exp == 0 && (sig & TopBit) != 0) {  // a denormal rounded up to the smallest normal
            exp = 1;
        }
    }
    return sig;
}

// The result of an arithmetic operation: sig:extra * 2^(exp - Bias - 63),
// rounded at the precision, with the full 15-bit exponent range.
F80 pack(bool sign, std::int32_t exp, std::uint64_t sig, std::uint64_t extra, Precision pc) {
    sig = round_nearest(exp, sig, extra, DropBits[static_cast<int>(pc)]);
    return exp >= MaxExp ? inf(sign) : make(sign, exp, sig);
}

// Two operands, at least one a NaN (Intel SDM vol. 1, table 4-7, x87 column):
// a quiet NaN wins over a signalling one, else the larger significand; with
// equal significands the positive one, whatever the operand order (measured).
F80 pick_nan(F80 a, F80 b) {
    if (!is_nan(b)) return quiet(a);
    if (!is_nan(a)) return quiet(b);
    const bool a_quiet = (a.sig & QuietBit) != 0;
    const bool b_quiet = (b.sig & QuietBit) != 0;
    if (a_quiet != b_quiet) return quiet(a_quiet ? a : b);
    if (a.sig != b.sig) return quiet(a.sig > b.sig ? a : b);
    return quiet(sign_of(a) ? b : a);
}

// a + b with neither a NaN.
F80 sum(Precision pc, F80 a, F80 b) {
    if (is_inf(a) || is_inf(b)) {
        if (is_inf(a) && is_inf(b) && sign_of(a) != sign_of(b)) return Indefinite;
        return is_inf(a) ? a : b;
    }
    if (is_zero(a) && is_zero(b)) return zero(sign_of(a) && sign_of(b));
    if (is_zero(a) || is_zero(b)) {
        const Num x = unpack(is_zero(a) ? b : a);  // still rounded to the precision
        return pack(x.sign, x.exp, x.sig, 0, pc);
    }
    Num x = unpack(a);
    Num y = unpack(b);
    if (x.exp < y.exp || (x.exp == y.exp && x.sig < y.sig)) std::swap(x, y);  // |x| >= |y|
    std::uint64_t ysig = y.sig;
    std::uint64_t extra = 0;
    shift_right_jam(ysig, extra, x.exp - y.exp);
    std::uint64_t sig = x.sig;
    std::int32_t exp = x.exp;
    if (x.sign == y.sign) {
        sig += ysig;
        if (sig < ysig) {  // carry: the sum has 65 bits
            shift_right_jam(sig, extra, 1);
            sig |= TopBit;
            ++exp;
        }
    } else {
        // (sig:0) - (ysig:extra). A jammed low bit cannot move the result
        // across a rounding boundary: the result is odd there and the
        // boundaries are even (the normalization below is at most one bit
        // whenever a bit was jammed).
        sig = sig - ysig - (extra != 0 ? 1 : 0);
        extra = 0 - extra;
        if (sig == 0 && extra == 0) return zero(false);  // exact cancellation: +0 to nearest
        const int n = sig != 0 ? std::countl_zero(sig) : 64 + std::countl_zero(extra);
        if (n >= 64) {
            sig = extra << (n - 64);
            extra = 0;
        } else if (n > 0) {
            sig = sig << n | extra >> (64 - n);
            extra <<= n;
        }
        exp -= n;
    }
    return pack(x.sign, exp, sig, extra, pc);
}

// 64 x 64 -> 128 bits from 32-bit halves.
void mul64(std::uint64_t a, std::uint64_t b, std::uint64_t& hi, std::uint64_t& lo) {
    constexpr std::uint64_t Low = 0xFFFFFFFF;
    const std::uint64_t p00 = (a & Low) * (b & Low);
    const std::uint64_t p01 = (a & Low) * (b >> 32);
    const std::uint64_t p10 = (a >> 32) * (b & Low);
    const std::uint64_t p11 = (a >> 32) * (b >> 32);
    const std::uint64_t mid = (p00 >> 32) + (p01 & Low) + (p10 & Low);
    lo = mid << 32 | (p00 & Low);
    hi = p11 + (p01 >> 32) + (p10 >> 32) + (mid >> 32);
}

// (u1:u0) / v with u1 < v and the top bit of v set: two steps of Knuth's
// algorithm D with 32-bit digits. Returns the quotient; rem gets the remainder.
std::uint64_t div128(std::uint64_t u1, std::uint64_t u0, std::uint64_t v, std::uint64_t& rem) {
    constexpr std::uint64_t Base = std::uint64_t{1} << 32;
    const std::uint64_t v1 = v >> 32;
    const std::uint64_t v0 = v & (Base - 1);
    std::uint64_t digits[2];
    std::uint64_t u = u1;  // the running remainder, below v
    for (int i = 0; i < 2; ++i) {
        const std::uint64_t next = i == 0 ? u0 >> 32 : u0 & (Base - 1);
        std::uint64_t q = u / v1;
        std::uint64_t r = u - q * v1;
        while (q >= Base || q * v0 > (r << 32 | next)) {
            --q;
            r += v1;
            if (r >= Base) break;
        }
        u = (u << 32 | next) - q * v;  // modulo 2^64; the true value is below v
        digits[i] = q;
    }
    rem = u;
    return digits[0] << 32 | digits[1];
}

// floor(sqrt(hi:lo)) for hi >= 2^62, digit by digit; tells whether the
// remainder is zero and whether it exceeds the root.
std::uint64_t sqrt128(std::uint64_t hi, std::uint64_t lo, bool& exact, bool& above_half) {
    std::uint64_t root = 0;
    std::uint64_t rem_hi = 0;
    std::uint64_t rem_lo = 0;
    for (int i = 0; i < 64; ++i) {
        rem_hi = rem_hi << 2 | rem_lo >> 62;
        rem_lo = rem_lo << 2 | hi >> 62;
        hi = hi << 2 | lo >> 62;
        lo <<= 2;
        const std::uint64_t trial_hi = root >> 62;  // 4 * root + 1
        const std::uint64_t trial_lo = root << 2 | 1;
        root <<= 1;
        if (rem_hi > trial_hi || (rem_hi == trial_hi && rem_lo >= trial_lo)) {
            rem_hi = rem_hi - trial_hi - (rem_lo < trial_lo ? 1 : 0);
            rem_lo -= trial_lo;
            root |= 1;
        }
    }
    exact = rem_hi == 0 && rem_lo == 0;
    // sqrt(n) >= root + 1/2  <=>  n - root^2 > root (the root of an integer is never a half)
    above_half = rem_hi != 0 || rem_lo > root;
    return root;
}

// |x| rounded to an integer, to nearest even or toward zero; x has
// exp - Bias <= 63, so the magnitude fits 64 bits.
std::uint64_t integer_magnitude(Num x, bool chop) {
    const std::int32_t e = x.exp - Bias;  // x = sig * 2^(e - 63)
    if (e >= 63) return x.sig;
    if (e < -1) return 0;
    const int drop = 63 - e;  // 1 .. 64
    std::uint64_t mag = drop == 64 ? 0 : x.sig >> drop;
    if (chop) return mag;
    const std::uint64_t rest = drop == 64 ? x.sig : x.sig << (64 - drop);  // dropped bits, left aligned
    if (rest > TopBit || (rest == TopBit && (mag & 1) != 0)) ++mag;
    return mag;
}

// fist/fistp of `bits` width; the integer indefinite on overflow or NaN.
std::int64_t to_integer(F80 x, bool chop, int bits) {
    const std::uint64_t limit = std::uint64_t{1} << (bits - 1);
    const auto indefinite = static_cast<std::int64_t>(0 - limit);
    if (is_nan(x) || is_inf(x)) return indefinite;
    if (is_zero(x)) return 0;
    const Num n = unpack(x);
    if (n.exp - Bias > 63) return indefinite;
    const std::uint64_t mag = integer_magnitude(n, chop);
    if (mag > limit - (n.sign ? 0 : 1)) return indefinite;
    return static_cast<std::int64_t>(n.sign ? 0 - mag : mag);
}

// The IEEE binary formats of memory operands.
struct Ieee {
    int frac;           // fraction bits
    std::int32_t bias;  // exponent bias; the all-ones exponent is 2 * bias + 1
    int sign_shift;
};
constexpr Ieee Single{23, 127, 31};
constexpr Ieee Double{52, 1023, 63};

// A NaN is quieted unless `keep_signalling`.
F80 from_ieee(std::uint64_t bits, Ieee f, bool keep_signalling = false) {
    const bool sign = ((bits >> f.sign_shift) & 1) != 0;
    const std::int32_t ones = 2 * f.bias + 1;
    const auto exp = static_cast<std::int32_t>((bits >> f.frac) & static_cast<std::uint64_t>(ones));
    const std::uint64_t m = bits & ((std::uint64_t{1} << f.frac) - 1);
    if (exp == ones) return m == 0 ? inf(sign) : make(sign, MaxExp, TopBit | (keep_signalling ? 0 : QuietBit) | m << (63 - f.frac));
    if (exp == 0) return m == 0 ? zero(sign) : scaled(sign, m, 1 - f.bias - f.frac);
    return scaled(sign, m | std::uint64_t{1} << f.frac, exp - f.bias - f.frac);
}

std::uint64_t to_ieee(F80 x, Ieee f) {
    const std::int32_t ones = 2 * f.bias + 1;
    const std::uint64_t sign = static_cast<std::uint64_t>(sign_of(x) ? 1 : 0) << f.sign_shift;
    const std::uint64_t inf_bits = sign | static_cast<std::uint64_t>(ones) << f.frac;
    if (is_nan(x)) return inf_bits | (x.sig | QuietBit) << 1 >> (64 - f.frac);  // top fraction bits, quieted
    if (is_inf(x)) return inf_bits;
    if (is_zero(x)) return sign;
    const Num n = unpack(x);
    std::int32_t exp = n.exp - Bias + f.bias;
    const std::uint64_t sig = round_nearest(exp, n.sig, 0, 63 - f.frac);
    if (exp >= ones) return inf_bits;
    return sign | static_cast<std::uint64_t>(exp) << f.frac | sig << 1 >> (64 - f.frac);
}

F80 from_integer(std::int64_t value) {
    if (value == 0) return Zero;
    const auto u = static_cast<std::uint64_t>(value);
    return scaled(value < 0, value < 0 ? 0 - u : u, 0);
}

}  // namespace

F80 ld_f32(std::uint32_t bits) { return from_ieee(bits, Single); }
F80 ld_f64(std::uint64_t bits) { return from_ieee(bits, Double); }
F80 arg_f32(std::uint32_t bits) { return from_ieee(bits, Single, true); }
F80 arg_f64(std::uint64_t bits) { return from_ieee(bits, Double, true); }
F80 ld_i16(std::int16_t value) { return from_integer(value); }
F80 ld_i32(std::int32_t value) { return from_integer(value); }
F80 ld_i64(std::int64_t value) { return from_integer(value); }

std::uint32_t st_f32(F80 x) { return static_cast<std::uint32_t>(to_ieee(x, Single)); }
std::uint64_t st_f64(F80 x) { return to_ieee(x, Double); }
std::int16_t st_i16(F80 x) { return static_cast<std::int16_t>(to_integer(x, false, 16)); }
std::int32_t st_i32(F80 x) { return static_cast<std::int32_t>(to_integer(x, false, 32)); }
std::int64_t st_i64(F80 x) { return to_integer(x, false, 64); }
std::int64_t ftol(F80 x) { return to_integer(x, true, 64); }

F80 add(Precision pc, F80 a, F80 b) {
    if (is_nan(a) || is_nan(b)) return pick_nan(a, b);
    return sum(pc, a, b);
}

F80 sub(Precision pc, F80 a, F80 b) {
    if (is_nan(a) || is_nan(b)) return pick_nan(a, b);
    return sum(pc, a, neg(b));
}

F80 mul(Precision pc, F80 a, F80 b) {
    if (is_nan(a) || is_nan(b)) return pick_nan(a, b);
    const bool sign = sign_of(a) != sign_of(b);
    if (is_inf(a) || is_inf(b)) return is_zero(a) || is_zero(b) ? Indefinite : inf(sign);
    if (is_zero(a) || is_zero(b)) return zero(sign);
    const Num x = unpack(a);
    const Num y = unpack(b);
    std::uint64_t hi = 0;
    std::uint64_t lo = 0;
    mul64(x.sig, y.sig, hi, lo);
    std::int32_t exp = x.exp + y.exp - Bias + 1;
    if ((hi & TopBit) == 0) {
        hi = hi << 1 | lo >> 63;
        lo <<= 1;
        --exp;
    }
    return pack(sign, exp, hi, lo, pc);
}

F80 div(Precision pc, F80 a, F80 b) {
    if (is_nan(a) || is_nan(b)) return pick_nan(a, b);
    const bool sign = sign_of(a) != sign_of(b);
    if (is_inf(a)) return is_inf(b) ? Indefinite : inf(sign);
    if (is_inf(b)) return zero(sign);
    if (is_zero(b)) return is_zero(a) ? Indefinite : inf(sign);
    if (is_zero(a)) return zero(sign);
    const Num x = unpack(a);
    const Num y = unpack(b);
    // The dividend is placed so that the 64-bit quotient has its top bit set.
    std::uint64_t hi = x.sig;
    std::uint64_t lo = 0;
    std::int32_t exp = x.exp - y.exp + Bias - 1;
    if (x.sig >= y.sig) {
        lo = hi << 63;
        hi >>= 1;
        ++exp;
    }
    std::uint64_t rem = 0;
    const std::uint64_t q = div128(hi, lo, y.sig, rem);
    // rem against y.sig - rem (the remainder against half the divisor) says
    // all rounding needs, as in sqrt.
    const std::uint64_t rest = y.sig - rem;
    const std::uint64_t extra = rem == 0 ? 0 : rem > rest ? 0xC000000000000000 : rem == rest ? TopBit : 0x4000000000000000;
    return pack(sign, exp, q, extra, pc);
}

F80 sqrt(Precision pc, F80 x) {
    if (is_nan(x)) return quiet(x);
    if (is_zero(x)) return x;  // sqrt(-0) = -0
    if (sign_of(x)) return Indefinite;
    if (is_inf(x)) return x;
    const Num n = unpack(x);
    // Radicand sig * 2^63 (even exponent) or sig * 2^64 (odd): its root has
    // 64 bits with the top one set.
    const std::int32_t e = n.exp - Bias;
    const bool odd = (e & 1) != 0;
    bool exact = false;
    bool above_half = false;
    const std::uint64_t root = sqrt128(odd ? n.sig : n.sig >> 1, odd ? 0 : n.sig << 63, exact, above_half);
    // The root is never exactly half way between two 64-bit values, so two
    // bits of extra say all rounding needs.
    const std::uint64_t extra = exact ? 0 : above_half ? 0xC000000000000000 : 0x4000000000000000;
    return pack(false, (e - (odd ? 1 : 0)) / 2 + Bias, root, extra, pc);
}

F80 neg(F80 x) { return {x.sig, static_cast<std::uint16_t>(x.se ^ 0x8000)}; }
F80 abs(F80 x) { return {x.sig, static_cast<std::uint16_t>(x.se & 0x7FFF)}; }

F80 rndint(F80 x) {
    if (is_nan(x)) return quiet(x);
    if (is_inf(x) || is_zero(x) || exp_of(x) - Bias >= 63) return x;
    const Num n = unpack(x);
    const std::uint64_t mag = integer_magnitude(n, false);
    return mag == 0 ? zero(n.sign) : scaled(n.sign, mag, 0);
}

Relation cmp(F80 a, F80 b) {
    if (is_nan(a) || is_nan(b)) return Relation::Unordered;
    if (is_zero(a) && is_zero(b)) return Relation::Equal;
    if (sign_of(a) != sign_of(b)) return sign_of(a) ? Relation::Less : Relation::Greater;
    if (a.se == b.se && a.sig == b.sig) return Relation::Equal;
    const bool a_larger = exp_of(a) != exp_of(b) ? exp_of(a) > exp_of(b) : a.sig > b.sig;
    return a_larger != sign_of(a) ? Relation::Greater : Relation::Less;
}

F80 ci_acos(Precision pc, F80 x, Fpatan fpatan) {
    // msvcrt classifies the binary64 copy of its argument and computes with
    // the 80-bit one. +0 and pi are stored constants; a NaN comes back as
    // its binary64 copy, the indefinite for everything else outside [-1, 1].
    const std::uint64_t d = st_f64(x);
    const auto exp = static_cast<std::int32_t>(d >> 52 & 0x7FF);
    const bool fraction = (d << 12) != 0;
    F80 result;
    if (exp < 0x3FF) {
        result = fpatan(sqrt(pc, mul(pc, add(pc, One, x), sub(pc, One, x))), x);
    } else if (exp == 0x3FF && !fraction) {
        if ((d >> 63) == 0) return Zero;
        result = Pi;
    } else {
        return exp == 0x7FF && fraction ? ld_f64(d) : Indefinite;
    }
    // Its exit stores an inexact result as a double and reloads it, unless
    // the control word is the default one, 53-bit nearest.
    return pc == Precision::P53 ? result : ld_f64(st_f64(result));
}

}  // namespace reck2::x87
