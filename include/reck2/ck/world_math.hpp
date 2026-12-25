#pragma once

// The world arithmetic seam (docs/spec/graph-bytecode.md 8.6, "floating
// point"; docs/impl/n2-world.md W4, W7): every matrix and box operation the
// CK layer does on the world area goes through these functions, so that
// an arithmetic variant (the original-arithmetic VxMath) replaces one unit
// (src/ck/world_math.cpp) on this side. They call the pinned VxMath by name:
// its header inlines and, for boxes_intersect, VxIntersect_BoxBox.cpp. Both
// units get the trace build's floating-point options (src/ck/CMakeLists.txt:
// no fused multiply-add). The blocks' and plug-ins' own VxMath inlines are
// compiled into their units and are not covered.

#include "CKAll.h"

namespace reck2::ck::world_math {

// Whether this build's VxMath inlines take their SSE branch (VX_SIMD_SSE), as
// the trace build's do (Windows x64, VxMath at SIMD level SSE2, no
// VX_SIMD_NONE). The scalar branch computes other bits (Vx3DInverseMatrix
// rounds 1/det once in double where the SSE branch multiplies by a float
// 1/det, VxMatrix.inl), so a build without it must keep the world blocks off
// (the gate, W11) instead of differing silently.
#if defined(VX_SIMD_SSE)
inline constexpr bool sse_branch = true;
#else
inline constexpr bool sse_branch = false;
#endif

// Vx3DMultiplyMatrix: result = a * b, affine.
void multiply(VxMatrix& result, const VxMatrix& a, const VxMatrix& b);
// Vx3DInverseMatrix: for |det| < EPSILON the result is left as it was, as in
// the original.
void inverse(VxMatrix& result, const VxMatrix& m);
// Vx3DMultiplyMatrixVector: result = m * v (result may be v).
void multiply_vector(VxVector* result, const VxMatrix& m, const VxVector* v);
// The patch RCK3dEntity::WorldPositionChanged makes to a valid inverse when
// only the translation moved: row 3 of `inverse` from its rotation rows and
// the translation row of `world`.
void patch_inverse_translation(VxMatrix& inverse, const VxMatrix& world);
// VxBbox::TransformFrom: the axis-aligned box around `box` moved by `m`.
void transform_box(VxBbox& result, const VxBbox& box, const VxMatrix& m);
// VxIntersect::OBBOBB of the two boxes, each oriented by its matrix (VxOBB);
// boxes that only touch intersect. Its dispatch table is the scalar one, as
// in the trace build (src/ck/CMakeLists.txt).
bool boxes_intersect(const VxBbox& box1, const VxMatrix& m1, const VxBbox& box2, const VxMatrix& m2);

}  // namespace reck2::ck::world_math
