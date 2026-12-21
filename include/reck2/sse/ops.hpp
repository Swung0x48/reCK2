#pragma once

// The SSE single-precision operations the 2002 VxMath.dll runs on every CPU
// with SSE: a portable software model, bit for bit, under the default MXCSR
// (round to nearest, no flush to zero, denormals are not zero, every exception
// masked). rcp and rsqrt are Intel's approximations. The rules are in
// docs/spec/sse-ops.md.
//
// A float crosses the interface as its IEEE bit pattern. Each function is one
// lane: the scalar (ss) instruction, or one lane of the packed (ps) one.
// andps, orps and xorps are the integer &, | and ^ of the bit patterns.

#include <cstdint>

namespace reck2::sse {

// addss/addps, subss/subps, mulss/mulps: the exact result rounded to nearest.
// A NaN result is the first operand if it is a NaN, else the second, quieted;
// an invalid operation gives the default NaN 0xFFC00000.
std::uint32_t add(std::uint32_t a, std::uint32_t b);
std::uint32_t sub(std::uint32_t a, std::uint32_t b);
std::uint32_t mul(std::uint32_t a, std::uint32_t b);

// minss/minps, maxss/maxps: a if a < b (a > b), else b unchanged, so a NaN
// in either operand or two zeros give b.
std::uint32_t min(std::uint32_t a, std::uint32_t b);
std::uint32_t max(std::uint32_t a, std::uint32_t b);

// cvttss2si, cvttps2pi, cvttps2dq: toward zero; a NaN or a value out of the
// int32 range gives INT32_MIN.
std::int32_t cvtt_i32(std::uint32_t a);

// rcpss/rcpps and rsqrtss/rsqrtps as Intel computes them: 12 significant bits
// from a table indexed by the top bits of the significand.
std::uint32_t rcp(std::uint32_t a);
std::uint32_t rsqrt(std::uint32_t a);

}  // namespace reck2::sse
