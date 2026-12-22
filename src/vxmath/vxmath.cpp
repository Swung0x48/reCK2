#include "reck2/vxmath/vxmath.hpp"

#include <cstddef>

#include "reck2/sse/ops.hpp"
#include "reck2/x87/ops.hpp"

// The order of the operations and of their operands is the original's machine
// code (docs/spec/vxmath.md). The order of the two operands of one SSE add or
// mul shows only when both are NaNs: the result is the first one.

namespace reck2::vxmath {
namespace {

constexpr std::uint32_t One = 0x3F800000;
constexpr std::uint32_t Half = 0x3F000000;

std::uint32_t abs(std::uint32_t a) { return a & 0x7FFFFFFF; }

}  // namespace

Vector multiply_vector(const Matrix& m, const Vector& v) {
    using namespace sse;
    Vector r;
    for (std::size_t j = 0; j < 3; ++j)
        r[j] = add(add(add(mul(m[j], v[0]), mul(m[4 + j], v[1])), mul(m[8 + j], v[2])), m[12 + j]);
    return r;
}

Matrix multiply(const Matrix& a, const Matrix& b) {
    using namespace sse;
    Matrix r;
    for (std::size_t j = 0; j < 4; ++j) {
        const auto term = [&](std::size_t row, std::size_t k) { return mul(b[row * 4 + k], a[k * 4 + j]); };
        r[j] = add(add(term(0, 0), term(0, 1)), term(0, 2));
        r[4 + j] = add(add(term(1, 0), term(1, 1)), term(1, 2));
        r[8 + j] = add(add(term(2, 1), term(2, 0)), term(2, 2));
        r[12 + j] = add(add(term(3, 2), a[12 + j]), add(term(3, 0), term(3, 1)));
    }
    r[15] = One;
    return r;
}

Box transform_box(const Box& box, const Matrix& m) {
    using namespace sse;
    Vector center, half;
    for (std::size_t i = 0; i < 3; ++i) {
        center[i] = mul(add(box.min[i], box.max[i]), Half);
        half[i] = mul(sub(box.min[i], box.max[i]), Half);
    }
    Box r;
    for (std::size_t j = 0; j < 3; ++j) {
        const std::uint32_t c = add(
            add(add(m[12 + j], mul(center[1], m[4 + j])), mul(center[0], m[j])), mul(center[2], m[8 + j]));
        const std::uint32_t h = add(
            add(abs(mul(m[j], half[0])), abs(mul(m[4 + j], half[1]))), abs(mul(m[8 + j], half[2])));
        r.max[j] = add(c, h);
        r.min[j] = sub(c, h);
    }
    return r;
}

std::optional<Matrix> inverse(x87_prec_t pc, const Matrix& m) {
    using namespace x87;
    const x87_ctx_t ctx = x87_ctx_make(pc, X87_ROUND_NEAREST);
    // fld m32, fmul m32.
    const auto product = [ctx](std::uint32_t a, std::uint32_t b) { return x87_mul(ctx, ld_f32(a), arg_f32(b)); };

    // The determinant's six terms, summed apart by sign (a NaN counts as negative).
    const F80 zero = x87_from_f32(0.0f);
    F80 positive = zero, negative = zero;
    const auto add_term = [&](F80 term) {
        const x87_rel_t sign = x87_compare(term, zero);
        F80& sum = sign == X87_LESS || sign == X87_UNORDERED ? negative : positive;
        sum = x87_add(ctx, sum, term);
    };
    const F80 p5_10 = product(m[5], m[10]);
    const F80 p6_9 = product(m[6], m[9]);
    // The first term is stored as a float; the others stay in registers.
    add_term(ld_f32(st_f32(x87_mul(ctx, p5_10, arg_f32(m[0])))));
    add_term(x87_mul(ctx, product(m[6], m[8]), arg_f32(m[1])));
    add_term(x87_mul(ctx, product(m[2], m[4]), arg_f32(m[9])));
    add_term(x87_neg(x87_mul(ctx, product(m[2], m[8]), arg_f32(m[5]))));
    add_term(x87_neg(x87_mul(ctx, product(m[4], m[10]), arg_f32(m[1]))));
    add_term(x87_neg(x87_mul(ctx, p6_9, arg_f32(m[0]))));

    const F80 det = x87_add(ctx, negative, positive);
    if (x87_compare(det, zero) == X87_EQUAL) return std::nullopt;
    const F80 stored_det = arg_f32(st_f32(det));
    // Singular too: the terms cancel to less than 1e-15 of their size.
    constexpr std::uint64_t Tiny = 0x3CD203AF9EE75616;
    const F80 ratio = x87_abs(x87_div(ctx, stored_det, x87_sub(ctx, positive, negative)));
    if (x87_compare(ratio, ld_f64(Tiny)) == X87_LESS) return std::nullopt;

    // The cofactors over the determinant; [0][0] takes its two products from floats.
    const F80 scale = x87_div(ctx, x87_from_f32(1.0f), stored_det);
    const auto cofactor = [&](std::size_t a, std::size_t b, std::size_t c, std::size_t d) {
        return x87_mul(ctx, x87_sub(ctx, product(m[a], m[b]), product(m[c], m[d])), scale);
    };
    Matrix r{};
    r[0] = st_f32(x87_mul(ctx, x87_sub(ctx, ld_f32(st_f32(p5_10)), arg_f32(st_f32(p6_9))), scale));
    r[1] = st_f32(x87_neg(cofactor(10, 1, 2, 9)));
    r[2] = st_f32(cofactor(6, 1, 2, 5));
    r[4] = st_f32(x87_neg(cofactor(4, 10, 6, 8)));
    r[5] = st_f32(cofactor(0, 10, 2, 8));
    r[6] = st_f32(x87_neg(cofactor(6, 0, 2, 4)));
    r[8] = st_f32(cofactor(4, 9, 8, 5));
    r[9] = st_f32(x87_neg(cofactor(0, 9, 8, 1)));
    r[10] = st_f32(cofactor(5, 0, 4, 1));
    // The translation, from the stored rotation; each column sums in its own order.
    const auto translation = [&](F80 first, F80 second, F80 third) {
        return st_f32(x87_neg(x87_add(ctx, x87_add(ctx, first, second), third)));
    };
    r[12] = translation(product(m[13], r[4]), product(r[0], m[12]), product(r[8], m[14]));
    r[13] = translation(product(r[5], m[13]), product(r[1], m[12]), product(m[14], r[9]));
    r[14] = translation(product(r[10], m[14]), product(m[13], r[6]), product(m[12], r[2]));
    r[15] = vxmath::One;
    return r;
}

}  // namespace reck2::vxmath
