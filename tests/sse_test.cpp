// The SSE single-precision operations (docs/spec/sse-ops.md), one case per
// rule. Every expected value was produced by the SSE unit of an Intel CPU
// (default MXCSR), not by the library.

#include "reck2/sse/ops.hpp"

#include "test.hpp"

#include <cstdint>

using namespace reck2::sse;

int main() {
    reck2::test::Suite suite;

    suite.run("arithmetic rounds once to nearest even", [](reck2::test::Suite& t) {
        RECK2_CHECK(t, add(0x3F800000, 0x33800000) == 0x3F800000u);  // 1 + 2^-24: tie, even
        RECK2_CHECK(t, add(0x3F800001, 0x33800000) == 0x3F800002u);  // tie, up to even
        RECK2_CHECK(t, add(0x3F800000, 0x33800001) == 0x3F800001u);  // just above the tie
        RECK2_CHECK(t, sub(0x3F800000, 0x3F800000) == 0x00000000u);  // x - x is +0
        RECK2_CHECK(t, add(0x80000000, 0x80000000) == 0x80000000u);
        RECK2_CHECK(t, mul(0x00800000, 0x3F000000) == 0x00400000u);  // subnormal result, no flush
        RECK2_CHECK(t, mul(0x00800001, 0x3F000000) == 0x00400000u);  // subnormal tie, even
        RECK2_CHECK(t, mul(0x7F7FFFFF, 0x40000000) == 0x7F800000u);
    });

    suite.run("NaNs: the first operand that is one, quieted", [](reck2::test::Suite& t) {
        RECK2_CHECK(t, add(0x7F800000, 0xFF800000) == 0xFFC00000u);  // inf - inf: the default NaN
        RECK2_CHECK(t, mul(0x00000000, 0x7F800000) == 0xFFC00000u);
        RECK2_CHECK(t, add(0x7FC00001, 0x7FC00002) == 0x7FC00001u);
        RECK2_CHECK(t, add(0x7FC00009, 0x7F800001) == 0x7FC00009u);  // a qNaN before an sNaN
        RECK2_CHECK(t, add(0x3F800000, 0xFF800005) == 0xFFC00005u);
    });

    suite.run("min and max return the second operand unless the first wins", [](reck2::test::Suite& t) {
        RECK2_CHECK(t, min(0x00000000, 0x80000000) == 0x80000000u);
        RECK2_CHECK(t, min(0x80000000, 0x00000000) == 0x00000000u);
        RECK2_CHECK(t, min(0x7F800001, 0x3F800000) == 0x3F800000u);
        RECK2_CHECK(t, min(0x3F800000, 0x7F800001) == 0x7F800001u);  // an sNaN comes back unchanged
        RECK2_CHECK(t, max(0x3F800000, 0x40000000) == 0x40000000u);
        RECK2_CHECK(t, max(0x7FC00000, 0xBF800000) == 0xBF800000u);
    });

    suite.run("cmplt and cmpnle: a NaN makes lt false and nle true", [](reck2::test::Suite& t) {
        RECK2_CHECK(t, cmplt(0x3F800000, 0x40000000) == 0xFFFFFFFFu);
        RECK2_CHECK(t, cmplt(0x00000000, 0x00000001) == 0xFFFFFFFFu);  // a subnormal is not zero
        RECK2_CHECK(t, cmplt(0x80000000, 0x00000000) == 0u);           // -0 == +0
        RECK2_CHECK(t, cmplt(0x7FC00000, 0x3F800000) == 0u);
        RECK2_CHECK(t, cmpnle(0x40000000, 0x3F800000) == 0xFFFFFFFFu);
        RECK2_CHECK(t, cmpnle(0x3F800000, 0x3F800000) == 0u);
        RECK2_CHECK(t, cmpnle(0x3F800000, 0x7F800001) == 0xFFFFFFFFu);
    });

    suite.run("cvtt truncates; out of range gives INT32_MIN", [](reck2::test::Suite& t) {
        RECK2_CHECK(t, cvtt_i32(0x4F000000) == INT32_MIN);  // 2^31
        RECK2_CHECK(t, cvtt_i32(0xCF000000) == INT32_MIN);  // -2^31, in range
        RECK2_CHECK(t, cvtt_i32(0x4EFFFFFF) == 0x7FFFFF80);
        RECK2_CHECK(t, cvtt_i32(0xC02CCCCD) == -2);         // -2.7
        RECK2_CHECK(t, cvtt_i32(0x7FC00000) == INT32_MIN);
    });

    suite.run("Intel's rcp and rsqrt", [](reck2::test::Suite& t) {
        RECK2_CHECK(t, rcp(0x3F800000) == 0x3F7FF000u);
        RECK2_CHECK(t, rcp(0x3FFFFFFF) == 0x3F000800u);
        RECK2_CHECK(t, rcp(0x40400000) == 0x3EAAA000u);
        RECK2_CHECK(t, rcp(0xC0000000) == 0xBEFFF000u);
        RECK2_CHECK(t, rcp(0x007FFFFF) == 0x7F800000u);  // a subnormal input counts as zero
        RECK2_CHECK(t, rcp(0x7E800000) == 0x00000000u);  // a subnormal result is flushed
        RECK2_CHECK(t, rcp(0x7E7FFFFF) == 0x00800800u);
        RECK2_CHECK(t, rcp(0xFF800000) == 0x80000000u);
        RECK2_CHECK(t, rcp(0x7F800001) == 0x7FC00001u);
        RECK2_CHECK(t, rsqrt(0x3F800000) == 0x3F7FF000u);
        RECK2_CHECK(t, rsqrt(0x3FFFFFFF) == 0x3F350800u);
        RECK2_CHECK(t, rsqrt(0x40400000) == 0x3F13C800u);
        RECK2_CHECK(t, rsqrt(0x7E800000) == 0x1FFFF000u);
        RECK2_CHECK(t, rsqrt(0x80000000) == 0xFF800000u);
        RECK2_CHECK(t, rsqrt(0xC0000000) == 0xFFC00000u);
        RECK2_CHECK(t, rsqrt(0xFF800000) == 0xFFC00000u);
    });

    return suite.finish();
}
