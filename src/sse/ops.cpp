#include "reck2/sse/ops.hpp"

#include "reck2/x87/ops.hpp"

#include <array>
#include <cstddef>

// The rules each function follows are in docs/spec/sse-ops.md; the hardware
// harness (outside the repository) is the judge of every one of them.

namespace reck2::sse {
namespace {

constexpr std::uint32_t Sign = 0x80000000;
constexpr std::uint32_t Quiet = 0x00400000;
constexpr std::uint32_t Inf = 0x7F800000;
constexpr std::uint32_t DefaultNaN = 0xFFC00000;

bool is_nan(std::uint32_t a) { return (a & ~Sign) > Inf; }

// The exact result is rounded to 64 bits by the x87 model, then once more to
// a float. The second rounding gives the correctly rounded float: a product of
// two floats is exact in 64 bits, and a sum rounded to 64 >= 2 * 24 + 2 bits
// first cannot change its nearest float (spec section 3).
template <class Op>
std::uint32_t arith(std::uint32_t a, std::uint32_t b, Op op) {
    if (is_nan(a)) return a | Quiet;
    if (is_nan(b)) return b | Quiet;
    return x87::st_f32(op(x87::Precision::P64, x87::ld_f32(a), x87::ld_f32(b)));
}

constexpr std::uint64_t isqrt(std::uint64_t n) {
    std::uint64_t lo = 0, hi = std::uint64_t{1} << 32;
    while (hi - lo > 1) {
        const std::uint64_t mid = (lo + hi) / 2;
        (mid * mid <= n ? lo : hi) = mid;
    }
    return lo;
}

// The 12 significant bits of each result, without the leading one: the
// reciprocal (square root) of the midpoint of the entry's input interval,
// rounded to nearest. These formulas reproduce every entry measured on an
// Intel CPU (spec section 4); none of the values is a tie.
// rcp: entry i covers 1 + i/2^11 .. 1 + (i+1)/2^11; 2^13 / (1 + (2i+1)/2^12).
constexpr std::array<std::uint16_t, 2048> RcpTable = [] {
    std::array<std::uint16_t, 2048> t{};
    for (std::size_t i = 0; i < t.size(); ++i)
        t[i] = static_cast<std::uint16_t>(((std::uint64_t{1} << 26) / (4097 + 2 * std::uint64_t{i}) + 1) / 2 - 4096);
    return t;
}();
// rsqrt: entry (k, j) covers s(1 + j/2^10) .. s(1 + (j+1)/2^10), s = 1 for an
// odd biased exponent (k = 0), 2 for an even one (k = 1); 2^13 / sqrt(s(1 + (2j+1)/2^11)).
constexpr std::array<std::uint16_t, 2048> RsqrtTable = [] {
    std::array<std::uint16_t, 2048> t{};
    for (std::size_t i = 0; i < t.size(); ++i) {
        const std::uint64_t s = 1 + (i >> 10), d = 2049 + 2 * std::uint64_t{i & 1023};
        t[i] = static_cast<std::uint16_t>((isqrt((std::uint64_t{1} << 39) / (s * d)) + 1) / 2 - 4096);
    }
    return t;
}();

}  // namespace

std::uint32_t add(std::uint32_t a, std::uint32_t b) { return arith(a, b, x87::add); }
std::uint32_t sub(std::uint32_t a, std::uint32_t b) { return arith(a, b, x87::sub); }
std::uint32_t mul(std::uint32_t a, std::uint32_t b) { return arith(a, b, x87::mul); }

std::uint32_t min(std::uint32_t a, std::uint32_t b) {
    return x87::cmp(x87::ld_f32(a), x87::ld_f32(b)) == x87::Relation::Less ? a : b;
}
std::uint32_t max(std::uint32_t a, std::uint32_t b) {
    return x87::cmp(x87::ld_f32(a), x87::ld_f32(b)) == x87::Relation::Greater ? a : b;
}

std::uint32_t cmplt(std::uint32_t a, std::uint32_t b) {
    return x87::cmp(x87::ld_f32(a), x87::ld_f32(b)) == x87::Relation::Less ? ~0u : 0;
}
std::uint32_t cmpnle(std::uint32_t a, std::uint32_t b) {
    const x87::Relation r = x87::cmp(x87::ld_f32(a), x87::ld_f32(b));
    return r == x87::Relation::Greater || r == x87::Relation::Unordered ? ~0u : 0;
}

std::int32_t cvtt_i32(std::uint32_t a) {
    const std::int64_t t = x87::ftol(x87::ld_f32(a));
    return t >= INT32_MIN && t <= INT32_MAX ? static_cast<std::int32_t>(t) : INT32_MIN;
}

// Inputs below the normal range count as zero (as if DAZ were set, also with
// the default MXCSR) and results below it are flushed to zero.
std::uint32_t rcp(std::uint32_t a) {
    const std::uint32_t sign = a & Sign, exp = a >> 23 & 0xFF;
    if (is_nan(a)) return a | Quiet;
    if (exp == 0xFF) return sign;
    if (exp == 0) return sign | Inf;
    if (exp >= 253) return sign;
    return sign | (253 - exp) << 23 | std::uint32_t{RcpTable[a >> 12 & 0x7FF]} << 11;
}

std::uint32_t rsqrt(std::uint32_t a) {
    const std::uint32_t exp = a >> 23 & 0xFF;
    if (is_nan(a)) return a | Quiet;
    if (exp == 0) return (a & Sign) | Inf;
    if (a & Sign) return DefaultNaN;
    if (exp == 0xFF) return 0;
    const std::uint32_t index = (~exp & 1) << 10 | (a >> 13 & 0x3FF);
    return (380 - exp) >> 1 << 23 | std::uint32_t{RsqrtTable[index]} << 11;
}

}  // namespace reck2::sse
