#pragma once
// Variant 2: the same operations on 64-bit integer significands, and nothing else. A register is s * 2^(e - 63) with the
// top bit of s set, or zero; e is an int. Float inputs cannot leave the x87's 15-bit exponent range in these formulas
// (every register stays between 2^-520 and 2^520), so no operation has an exceptional case: denormal floats are normal
// registers. Infinities and NaNs only set `bad`; the caller then runs the model.
// The quotient and the root with their remainders are libx87's integer routines.
#include <libx87/x87.h>
#include <bit>
#include <cstdint>

struct Hits { unsigned long long tie24, tie64, store_tie, tiny_store; };   // how often the inputs reach the hard cases

template <int P, bool Count = false> struct Integers {
    static_assert(P == 24 || P == 64);
    struct F { std::uint64_t s; int e; std::uint32_t neg; };
    static constexpr std::uint64_t Half = std::uint64_t{1} << 63;
    bool bad = false;
    Hits *hits = nullptr;

    // (s : rest) with the top bit of s set, rounded once to P bits, to nearest, ties to even.
    F round(std::uint32_t neg, int e, std::uint64_t s, std::uint64_t rest) const {
        std::uint64_t up;
        if constexpr (P == 64) {
            up = (rest > Half) | ((rest == Half) & s);
            if constexpr (Count) hits->tie64 += rest == Half;
            s += up;
        } else {
            const std::uint64_t cut = (s << 24) | (rest != 0);
            s >>= 40;
            up = (cut > Half) | ((cut == Half) & s);
            if constexpr (Count) hits->tie24 += cut == Half;
            s = (s + up) << 40;
        }
        const bool carry = s == 0;   // all ones rounded up
        return {carry ? Half : s, e + carry, neg};
    }
    F load(float v) {
        const auto b = std::bit_cast<std::uint32_t>(v);
        const std::uint32_t neg = b >> 31, exp = (b >> 23) & 0xff, m = b & 0x7fffff;
        bad |= exp == 0xff;
        if (exp) return {std::uint64_t{m | 0x800000} << 40, int(exp) - 127, neg};
        if (!m) return {0, 0, neg};
        const int z = std::countl_zero(m);
        return {std::uint64_t{m} << (32 + z), -118 - z, neg};
    }
    float store(F v) {
        if (!v.s) return std::bit_cast<float>(v.neg << 31);
        const int b = v.e + 127, t = b > 0 ? 40 : 41 - b;
        const std::uint64_t kept = t < 64 ? v.s >> t : 0, rest = t < 64 ? v.s << (64 - t) : t == 64 ? v.s : 1;
        if constexpr (Count) hits->store_tie += rest == Half, hits->tiny_store += b <= 0;
        // A carry out of the fraction moves into the exponent field, also from the largest denormal to the least normal.
        std::uint64_t bits = kept + ((rest > Half) | ((rest == Half) & kept)) + (b > 1 ? std::uint64_t(b - 1) << 23 : 0);
        if (bits >= 0x7f800000) bits = 0x7f800000;
        return std::bit_cast<float>(std::uint32_t(bits) | v.neg << 31);
    }
    F mul(F a, F b) const {
        if (!a.s || !b.s) return {0, 0, a.neg ^ b.neg};
        const auto p = x87_fast_mul64(a.s, b.s);
        const int top = int(p.hi >> 63);
        return top ? round(a.neg ^ b.neg, a.e + b.e + 1, p.hi, p.lo) : round(a.neg ^ b.neg, a.e + b.e, p.hi << 1 | p.lo >> 63, p.lo << 1);
    }
    F add(F a, F b) const {
        if (!b.s) return a.s ? a : F{0, 0, a.neg & b.neg};
        if (!a.s) return b;
        if (a.e < b.e || (a.e == b.e && a.s < b.s)) { const F t = a; a = b; b = t; }
        const int gap = a.e - b.e;
        if (gap > 65) return a;   // less than half a unit of a, even just below a power of two
        const std::uint64_t hi = gap < 64 ? b.s >> gap : 0;
        const std::uint64_t lo = gap < 64 ? (b.s << 1) << (63 - gap) : gap == 64 ? b.s : b.s >> 1 | (b.s & 1);
        if (a.neg == b.neg) {
            const std::uint64_t s = a.s + hi;
            return s >= a.s ? round(a.neg, a.e, s, lo) : round(a.neg, a.e + 1, Half | s >> 1, s << 63 | (lo != 0));
        }
        std::uint64_t l = 0 - lo, h = a.s - hi - (lo != 0);
        if (!(h | l)) return {0, 0, 0};
        const int z = h ? std::countl_zero(h) : 64 + std::countl_zero(l);
        if (z >= 64) h = l << (z - 64), l = 0;
        else if (z) h = h << z | l >> (64 - z), l <<= z;
        return round(a.neg, a.e - z, h, l);
    }
    F sub(F a, F b) const { b.neg ^= 1; return add(a, b); }
    F div(F a, F b) {   // b = 0 is left to the model
        if (!b.s) { bad = true; return a; }
        if (!a.s) return {0, 0, a.neg ^ b.neg};
        const bool less = a.s < b.s;
        std::uint64_t r;
        const std::uint64_t q = x87_fast_div128(less ? a.s : a.s >> 1, less ? 0 : a.s << 63, b.s, &r);
        // q is the 64-bit quotient rounded down; 2r against b says where in the last unit the true quotient is.
        return round(a.neg ^ b.neg, a.e - b.e - less, q, !r ? 0 : r > b.s - r ? Half | 1 : r == b.s - r ? Half : 1);
    }
    F sqrt(F a) {
        if (!a.s || a.neg) { bad |= a.s != 0; return a; }
        const unsigned odd = a.e & 1;
        std::uint64_t rest;
        const std::uint64_t q = x87_fast_sqrt_parts(a.s, odd, &rest);
        return round(0, (a.e - int(odd)) / 2, q, rest);
    }
    bool equal(F a, F b) const { return a.s == b.s && (!a.s || (a.e == b.e && a.neg == b.neg)); }
};
