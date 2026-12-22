#pragma once

// Functions of the original 2002 VxMath.dll, bit for bit, written with the
// operations of sse/ops.hpp, x87/ops.hpp and libx87. Which function
// belongs to which arithmetic, and its order of operations, is in
// docs/spec/vxmath.md.
//
// Floats are IEEE bit patterns, as in the operation libraries. Results are
// returned by value, so a caller may store one over its own input. That is
// what the original does too for multiply_vector and transform_box; for the
// other two its result differs when the destination is an input, and that case
// is not here: these are its results for a destination apart from the inputs.

#include <array>
#include <cstdint>
#include <optional>

#include <libx87/x87.h>

namespace reck2::vxmath {

using Vector = std::array<std::uint32_t, 3>;

// VxMatrix: element [row][column] at row * 4 + column, the translation in row 3.
using Matrix = std::array<std::uint32_t, 16>;

// VxBbox, in its field order.
struct Box {
    Vector max, min;

    friend bool operator==(const Box&, const Box&) = default;
};

// Vx3DMultiplyMatrixVector: the point v moved by m.
Vector multiply_vector(const Matrix& m, const Vector& v);

// Vx3DMultiplyMatrix: b first, then a. Column 3 of b is never read; rows 0-2
// of the result's column 3 come from a's column 3, [3][3] is always 1.
Matrix multiply(const Matrix& a, const Matrix& b);

// VxBbox::TransformFrom: the axis-aligned box around `box` moved by m.
Box transform_box(const Box& box, const Matrix& m);

// Vx3DInverseMatrix, x87 at the caller's precision: the inverse of an affine
// matrix (column 3 of m is never read), or nothing for a singular one, where
// the original leaves its destination as it was.
std::optional<Matrix> inverse(x87_prec_t pc, const Matrix& m);

}  // namespace reck2::vxmath
