#include "reck2/ck/world_math.hpp"

#include "VxIntersect.h"
#include "VxOBB.h"

namespace reck2::ck::world_math {

void multiply(VxMatrix& result, const VxMatrix& a, const VxMatrix& b) {
    Vx3DMultiplyMatrix(result, a, b);
}

void inverse(VxMatrix& result, const VxMatrix& m) {
    Vx3DInverseMatrix(result, m);
}

void multiply_vector(VxVector* result, const VxMatrix& m, const VxVector* v) {
    Vx3DMultiplyMatrixVector(result, m, v);
}

// The one floating-point expression the handle layer writes out itself: the
// render engine computes it inline (Source/RenderEngine/src/CK3dEntity.cpp,
// RCK3dEntity::WorldPositionChanged), so its order of operations is part of
// the result and is kept here: inv[3][j] = -(inv[0][j]*tx + inv[1][j]*ty +
// inv[2][j]*tz), summed left to right.
void patch_inverse_translation(VxMatrix& inverse, const VxMatrix& world) {
    const float tx = world[3][0];
    const float ty = world[3][1];
    const float tz = world[3][2];
    for (int j = 0; j < 3; ++j)
        inverse[3][j] = -(inverse[0][j] * tx + inverse[1][j] * ty + inverse[2][j] * tz);
}

void transform_box(VxBbox& result, const VxBbox& box, const VxMatrix& m) {
    result.TransformFrom(box, m);
}

bool boxes_intersect(const VxBbox& box1, const VxMatrix& m1, const VxBbox& box2, const VxMatrix& m2) {
    return VxIntersect::OBBOBB(VxOBB(box1, m1), VxOBB(box2, m2)) != FALSE;
}

}  // namespace reck2::ck::world_math
