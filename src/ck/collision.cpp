// The collision manager (graph-bytecode.md 8.6; n2-world.md W7): the one
// member a listed block calls, BoxBoxIntersection (Box Box Intersection).
// Written here, not the plug-in's own source: the plug-in does not link
// without CK's attribute manager and levels. The rule is
// Collision/CKCollisionManager_AdvancedIntersectionFunctions.cpp.

#include "handles.hpp"
#include "managers.hpp"
#include "reck2/ck/world_math.hpp"

namespace reck2::ck {

CollisionManager::CollisionManager(CKContext* context) : CKCollisionManager(context, "Collision Manager") {
    context->RegisterNewManager(this);
}

// CollisionManager::BoxBoxIntersection with neither hierarchy flag and both
// boxes local, what Box Box Intersection asks for without a hierarchy: each
// entity's local box, oriented by its world matrix. Every other combination
// is fatal. CK takes a character's body part instead of the character; a
// character has no handle class, so none gets here.
CKBOOL CollisionManager::BoxBoxIntersection(CK3dEntity* ent1, CKBOOL hiera1, CKBOOL local1, CK3dEntity* ent2,
                                            CKBOOL hiera2, CKBOOL local2) {
    if (hiera1 || hiera2 || !local1 || !local2)
        fatal("CKCollisionManager::BoxBoxIntersection with a hierarchy or a world box");
    return world_math::boxes_intersect(ent1->GetBoundingBox(TRUE), ent1->GetWorldMatrix(),
                                       ent2->GetBoundingBox(TRUE), ent2->GetWorldMatrix());
}

}  // namespace reck2::ck
