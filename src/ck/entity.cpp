// The 3D entity handle (docs/spec/graph-bytecode.md 8.6, "entity";
// docs/impl/n2-world.md W4, boxes W7): the members of CK3dEntity the listed
// blocks call, on the world area's entity record. The rules are the render
// engine's RCK3dEntity (Ballanced, Source/RenderEngine/src/CK3dEntity.cpp;
// function names below), written here from the facts the spec states, not
// copied.
// Its floating point goes through the world arithmetic seam (world_math.hpp).
//
// The propagation works on records by CK_ID, never through handles: a child
// or parent may have no handle yet. A record a step needs and the world area
// does not have is fatal. RCK3dEntity::WorldMatrixChanged is not written: its
// callers (SetWorldMatrix, physics) are not built this round.

#include <cstddef>
#include <cstdint>
#include <cstring>
#include <string>
#include <type_traits>

#include "handles.hpp"
#include "reck2/ck/context.hpp"
#include "reck2/ck/world_math.hpp"

namespace reck2::ck {

namespace {

static_assert(sizeof(VxMatrix) == sizeof(state::Matrix) && std::is_standard_layout_v<VxMatrix>,
              "state::Matrix stands for a VxMatrix");
static_assert(sizeof(VxBbox) == sizeof(state::Box) && std::is_standard_layout_v<VxBbox> &&
                  offsetof(VxBbox, Max) == offsetof(state::Box, max) && offsetof(VxBbox, Min) == offsetof(state::Box, min),
              "state::Box stands for a VxBbox");
static_assert(state::UnmodelledMoveableFlags == (VX_MOVEABLE_HASMOVED | VX_MOVEABLE_RESERVED2));

// A moveable flag as a bit of the record's word (the header's enum is int).
constexpr std::uint32_t bit(VX_MOVEABLE_FLAGS flag) {
    return static_cast<std::uint32_t>(flag);
}

const VxMatrix& vx(const state::Matrix& m) {
    return *reinterpret_cast<const VxMatrix*>(&m);
}
VxMatrix& vx(state::Matrix& m) {
    return *reinterpret_cast<VxMatrix*>(&m);
}
VxBbox& vx(state::Box& b) {
    return *reinterpret_cast<VxBbox*>(&b);
}

state::EntityRow& entity_row(state::World& world, CK_ID id) {
    if (state::EntityRow* row = world.entity(id))
        return *row;
    no_record(id, "entity");
}

// The handle of an entity CK_ID (parent, child): nullptr for 0 and for a
// CK_ID known absent.
CK3dEntity* entity_handle(CKContext* context, CK_ID id) {
    CKBeObject* o = context_of(*context).world_object(id);
    if (o && !CKIsChildClassOf(o, CKCID_3DENTITY)) {
        const std::string what = "CK_ID " + std::to_string(id) + " is no 3D entity";
        fatal(what.c_str());
    }
    return static_cast<EntityHandle*>(o);
}

// RCK3dEntity::GetInverseWorldMatrix: with the valid bit clear, sets it and
// computes the full inverse.
const state::Matrix& inverse_world(state::World& world, CK_ID id) {
    state::EntityRow& e = entity_row(world, id);
    if (!(e.moveable_flags & VX_MOVEABLE_INVERSEWORLDMATVALID)) {
        e.moveable_flags |= VX_MOVEABLE_INVERSEWORLDMATVALID;
        world_math::inverse(vx(e.inverse_world), vx(e.world));
    }
    return e.inverse_world;
}

void local_matrix_changed(state::World& world, CK_ID id);

// The steps every *Changed function shares (graph-bytecode.md 8.6, steps 1,
// 2 and 5) around its own: `clear` leaves the moveable bits it clears; then
// HASMOVED and RESERVED2 as the render engine sets them (CK also puts the
// entity on the render manager's moved list: not modelled); `own` updates
// the matrices; then the children in their order, skipping those with
// DONTUPDATEFROMPARENT (and so their subtrees): with keep_children each
// child's local matrix from this entity's inverse (filled first) and the
// child's world matrix, else LocalMatrixChanged on each child, recursively.
template <class Own>
void changed(state::World& world, CK_ID id, bool keep_children, std::uint32_t clear, Own own) {
    state::EntityRow& e = entity_row(world, id);
    e.moveable_flags &= ~clear;
    if (e.moveable_flags & VX_MOVEABLE_HASMOVED)
        e.moveable_flags &= ~bit(VX_MOVEABLE_RESERVED2);
    else
        e.moveable_flags |= VX_MOVEABLE_HASMOVED;
    own(e);
    if (keep_children)
        inverse_world(world, id);
    for (const CK_ID c : e.children) {
        state::EntityRow& child = entity_row(world, c);
        if (child.moveable_flags & VX_MOVEABLE_DONTUPDATEFROMPARENT)
            continue;
        if (keep_children)
            world_math::multiply(vx(child.local), vx(e.inverse_world), vx(child.world));
        else
            local_matrix_changed(world, c);
    }
}

// RCK3dEntity::LocalMatrixChanged: the world matrix from the parent's world
// matrix and the local one. Only the propagation calls it, and never with
// keep_children.
void local_matrix_changed(state::World& world, CK_ID id) {
    constexpr std::uint32_t clear = VX_MOVEABLE_UPTODATE | VX_MOVEABLE_WORLDALIGNED | VX_MOVEABLE_INVERSEWORLDMATVALID;
    changed(world, id, false, clear, [&](state::EntityRow& e) {
        if (e.parent)
            world_math::multiply(vx(e.world), vx(entity_row(world, e.parent).world), vx(e.local));
        else
            e.world = e.local;
    });
}

// RCK3dEntity::WorldPositionChanged: the local matrix from the parent's
// inverse (a cache-filling read of the parent) and the world matrix; the
// inverse stays valid, and a valid one gets only its translation patched.
void world_position_changed(state::World& world, CK_ID id, bool keep_children) {
    constexpr std::uint32_t clear = VX_MOVEABLE_UPTODATE | VX_MOVEABLE_WORLDALIGNED;
    changed(world, id, keep_children, clear, [&](state::EntityRow& e) {
        if (e.parent)
            world_math::multiply(vx(e.local), vx(inverse_world(world, e.parent)), vx(e.world));
        else
            e.local = e.world;
        if (e.moveable_flags & VX_MOVEABLE_INVERSEWORLDMATVALID)
            world_math::patch_inverse_translation(vx(e.inverse_world), vx(e.world));
    });
}

}  // namespace

int EntityHandle::GetChildrenCount() const {
    return static_cast<int>(entity_row(world_of(m_Context), m_ID).children.size());
}

// RCK3dEntity::GetChild indexes its children without a check: out of range is
// undefined in CK, fatal here.
CK3dEntity* EntityHandle::GetChild(int pos) const {
    const state::EntityRow& e = entity_row(world_of(m_Context), m_ID);
    if (pos < 0 || static_cast<std::size_t>(pos) >= e.children.size())
        fatal("CK3dEntity::GetChild out of range");
    return entity_handle(m_Context, e.children[static_cast<std::size_t>(pos)]);
}

CK3dEntity* EntityHandle::GetParent() const {
    return entity_handle(m_Context, entity_row(world_of(m_Context), m_ID).parent);
}

// RCK3dEntity::SetPosition: row 3 of the world matrix is Pos, or Ref's
// Transform of it for any Ref (parent or not); then WorldPositionChanged.
void EntityHandle::SetPosition(const VxVector* Pos, CK3dEntity* Ref, CKBOOL KeepChildren) {
    state::World& world = world_of(m_Context);
    float* position = entity_row(world, m_ID).world.m[3];
    if (Ref)
        Ref->Transform(reinterpret_cast<VxVector*>(position), Pos);
    else
        std::memcpy(position, Pos, sizeof(VxVector));
    world_position_changed(world, m_ID, KeepChildren != FALSE);
}

// RCK3dEntity::GetPosition: without Ref row 3 of the world matrix; with the
// parent as Ref (a pointer compare) row 3 of the local matrix. Any other Ref
// goes through Ref->InverseTransform in CK, which fills Ref's inverse: fatal
// (graph-bytecode.md 8.6, cut).
void EntityHandle::GetPosition(VxVector* Pos, CK3dEntity* Ref) const {
    const state::EntityRow& e = entity_row(world_of(m_Context), m_ID);
    if (Ref && Ref != GetParent())
        fatal("CK3dEntity::GetPosition relative to an entity other than the parent");
    std::memcpy(Pos, (Ref ? e.local : e.world).m[3], sizeof(VxVector));
}

const VxMatrix& EntityHandle::GetLocalMatrix() const {
    return vx(entity_row(world_of(m_Context), m_ID).local);
}

const VxMatrix& EntityHandle::GetWorldMatrix() const {
    return vx(entity_row(world_of(m_Context), m_ID).world);
}

const VxMatrix& EntityHandle::GetInverseWorldMatrix() const {
    return vx(inverse_world(world_of(m_Context), m_ID));
}

// RCK3dEntity::Transform without Ref: the world matrix times Src. With a Ref
// CK multiplies by Ref's inverse, filling it; no listed block does: fatal.
void EntityHandle::Transform(VxVector* Dest, const VxVector* Src, CK3dEntity* Ref) const {
    if (Ref)
        fatal("CK3dEntity::Transform with a referential");
    world_math::multiply_vector(Dest, vx(entity_row(world_of(m_Context), m_ID).world), Src);
}

// RCK3dEntity::UpdateBox, which ignores its argument. A user box (USERBOX)
// is the local box; else the current mesh's box is, taken when the entity or
// the mesh is not up to date; without a mesh the world box is the point of
// the entity's position. Fatal where the mesh record does not say what CK
// would compute: a mesh box not up to date (CK: from the vertices) and a skin
// (CK merges the bones' box).
void EntityHandle::UpdateBox(CKBOOL) {
    state::World& world = world_of(m_Context);
    state::EntityRow& e = entity_row(world, m_ID);
    if (!(e.moveable_flags & VX_MOVEABLE_USERBOX)) {
        if (!e.mesh) {
            std::memcpy(e.world_box.max, e.world.m[3], sizeof e.world_box.max);
            std::memcpy(e.world_box.min, e.world.m[3], sizeof e.world_box.min);
            e.local_box = {};
            e.moveable_flags &= ~bit(VX_MOVEABLE_BOXVALID);
            return;
        }
        const state::MeshRow* mesh = world.mesh(e.mesh);
        if (!mesh)
            no_record(e.mesh, "mesh");
        if (!mesh->box_up_to_date)
            fatal("CK3dEntity::UpdateBox with a mesh box not up to date");
        if (e.moveable_flags & VX_MOVEABLE_UPTODATE)
            return;
        if (e.skinned)
            fatal("CK3dEntity::UpdateBox of an entity with a skin");
        e.local_box = mesh->local_box;
        e.moveable_flags |= VX_MOVEABLE_UPTODATE;
    }
    e.moveable_flags |= VX_MOVEABLE_BOXVALID;
    world_math::transform_box(vx(e.world_box), vx(e.local_box), vx(e.world));
}

// RCK3dEntity::GetBoundingBox: a cache-filling read. The reference stays; its
// value holds until the next box update.
const VxBbox& EntityHandle::GetBoundingBox(CKBOOL Local) {
    UpdateBox(!Local);
    state::EntityRow& e = entity_row(world_of(m_Context), m_ID);
    return vx(Local ? e.local_box : e.world_box);
}

// RCK3dEntity::Show: CKObject::Show on the object flags (the object row,
// then the handle's display bits, the field rule), then the moveable
// VISIBLE and HIERARCHICALHIDE bits. The scene graph notice is render-only.
void EntityHandle::Show(CK_OBJECT_SHOWOPTION show) {
    state::World& world = world_of(m_Context);
    std::uint32_t object_flags = world.object(m_ID)->object_flags & ~(CK_OBJECT_VISIBLE | CK_OBJECT_HIERACHICALHIDE);
    if (show == CKSHOW)
        object_flags |= CK_OBJECT_VISIBLE;
    else if (show == CKHIERARCHICALHIDE)
        object_flags |= CK_OBJECT_HIERACHICALHIDE;
    world.set_object_flags(m_ID, object_flags);
    write_world_fields(*this, *world.object(m_ID));

    std::uint32_t& flags = entity_row(world, m_ID).moveable_flags;
    flags &= ~bit(VX_MOVEABLE_HIERARCHICALHIDE);
    if (show & CKSHOW) {
        flags |= VX_MOVEABLE_VISIBLE;
    } else {
        flags &= ~bit(VX_MOVEABLE_VISIBLE);
        if (show & CKHIERARCHICALHIDE)
            flags |= VX_MOVEABLE_HIERARCHICALHIDE;
    }
}

}  // namespace reck2::ck
