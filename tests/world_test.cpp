// The world area of the stand-in world (docs/spec/graph-bytecode.md 8.6;
// docs/impl/n2-world.md W3 to W7): one handle per CK_ID, the three states
// of a CK_ID behind CKContext::GetObject, the members that take an object
// from a parameter, the entity transforms, the bounding boxes, the group
// and array members, and the managers.
// The CK_IDs and names are made up; the matrices are translations by small
// powers of two, so that every expected value is exact in either VxMath
// branch: the tests check the rules, the traces the rounding. A scale of 2
// keeps the order of a product visible.

#include <csignal>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <tuple>
#include <vector>

#include "TimeManager.h"
#include "reck2/ck/context.hpp"
#include "reck2/ck/world_math.hpp"
#include "reck2/state/world.hpp"
#include "test.hpp"

namespace {

namespace pg = reck2::program;

constexpr pg::Guid BeObjectType{0x71d80779, 0x402f42f3};  // CKPGUID_BEOBJECT
constexpr pg::Guid LevelType{0x10584787, 0x76932f77};     // CKPGUID_LEVEL

reck2::state::ObjectRow row(std::uint32_t cls, const char* name) {
    return {true, cls, name, CK_OBJECT_VISIBLE, {}};
}

// A local holding `id`, with its CK_ID and row in the object table.
pg::ParamId id_local(reck2::vm::Vm& vm, pg::BehaviorId owner, std::uint32_t object_id, pg::Guid type) {
    const pg::ParamId p = vm.module.new_param(pg::ParamClass::Local, type, "Id");
    vm.module.param_mut(p)->object_id = object_id;
    vm.module.param_mut(p)->owner = owner;
    vm.objects[object_id] = {p, nullptr};
    return p;
}

// The trace build is Windows x64; CI's other build is Linux x64. Both must
// take the VxMath branch the trace build takes (world_math.hpp).
#if defined(_M_X64) || defined(__x86_64__)
static_assert(reck2::ck::world_math::sse_branch);
#endif

// An entity record whose world matrix translates by (x, y, z) and whose
// local matrix by (lx, ly, lz).
reck2::state::EntityRow entity(float x, float y, float z, float lx, float ly, float lz, std::uint32_t parent,
                               std::vector<std::uint32_t> children) {
    reck2::state::EntityRow e;
    for (int i = 0; i < 4; ++i)
        e.world.m[i][i] = e.local.m[i][i] = 1;
    const float w[3] = {x, y, z};
    const float l[3] = {lx, ly, lz};
    for (int j = 0; j < 3; ++j) {
        e.world.m[3][j] = w[j];
        e.local.m[3][j] = l[j];
    }
    e.parent = parent;
    e.children = std::move(children);
    return e;
}

void scale(reck2::state::Matrix& m, float s) {
    for (int i = 0; i < 3; ++i)
        m.m[i][i] = s;
}

bool translates(const VxMatrix& m, float x, float y, float z) {
    return m[3][0] == x && m[3][1] == y && m[3][2] == z;
}
bool translates(const reck2::state::Matrix& m, float x, float y, float z) {
    return m.m[3][0] == x && m.m[3][1] == y && m.m[3][2] == z;
}

void put_id(reck2::vm::Vm& vm, pg::ParamId p, std::uint32_t id) {
    std::uint8_t bytes[4];
    std::memcpy(bytes, &id, 4);
    vm.store.set_value_raw(p, bytes);
}

// Block functions making TT_Timer's calls on the TT time manager, found as
// TT_Timer finds it (TT_Toolbox_RT/Behaviors/Timer.cpp).
int tt_reset(const CKBehaviorContext& c) {
    TimeManager::GetManager(c.Context)->Reset();
    return CKBR_OK;
}
int tt_pause(const CKBehaviorContext& c) {
    TimeManager::GetManager(c.Context)->Pause();
    return CKBR_OK;
}
int tt_play(const CKBehaviorContext& c) {
    TimeManager::GetManager(c.Context)->Play();
    return CKBR_OK;
}
int tt_elapse(const CKBehaviorContext& c) {
    TimeManager::GetManager(c.Context)->Elapse(c.DeltaTime);
    return CKBR_OK;
}

// `world_test unknown`: once the world area has a record, a CK_ID without
// one is fatal, never NULL. reck2::ck::fatal ends in std::abort; the SIGABRT
// handler makes that a normal exit, and CTest checks the message.
int unknown_is_fatal() {
    std::signal(SIGABRT, [](int) { std::_Exit(0); });
    CKContext* ctx = nullptr;
    if (CKCreateContext(&ctx, nullptr, 0, 0) != CK_OK || !ctx)
        return 1;
    reck2::ck::context_of(*ctx).vm().store.world().set_object(700, row(CKCID_BEOBJECT, "Thing"));
    ctx->GetObject(701);
    std::fprintf(stderr, "GetObject of a CK_ID without a world record came back\n");
    return 1;
}

}  // namespace

int main(int argc, char** argv) {
    if (argc > 1 && std::strcmp(argv[1], "unknown") == 0)
        return unknown_is_fatal();
    reck2::test::Suite suite;

    suite.run("one handle per CK_ID: delivery, GetOwner, GetTarget and GetObject agree; known absent is NULL",
              [](reck2::test::Suite& t) {
                  CKContext* ctx = nullptr;
                  if (!RECK2_CHECK(t, CKCreateContext(&ctx, nullptr, 0, 0) == CK_OK && ctx)) return;
                  reck2::ck::Context& context = reck2::ck::context_of(*ctx);
                  reck2::vm::Vm& vm = context.vm();
                  const pg::BehaviorId b = vm.module.new_behavior("Script");
                  vm.module.behavior_mut(b)->object_id = 2001;
                  vm.module.behavior_mut(b)->owner_object = 500;
                  vm.objects[2001] = {b, nullptr};
                  vm.store.sync(vm.module);
                  context.sync();
                  CKBehavior* beh = context.behavior(b);

                  // No world record yet (round two's traces): the owner is a
                  // plain CKBeObject, not NULL, and the messages go to it.
                  const CKMessageType types[] = {3};
                  context.set_last_frame_messages(500, types);
                  CKObject* owner = ctx->GetObject(500);
                  if (!RECK2_CHECK(t, owner != nullptr)) return;
                  RECK2_CHECK(t, beh->GetOwner() == owner && beh->GetTarget() == owner);  // no target parameter
                  RECK2_CHECK(t, beh->GetOwner()->GetLastFrameMessageCount() == 1);
                  RECK2_CHECK(t, owner->GetClassID() == CKCID_BEOBJECT && owner->GetID() == 500);

                  // Rows arrive: the same handle takes its row's class, name
                  // and display bits at the next sync; a known absent CK_ID
                  // and CK_ID 0 give NULL.
                  reck2::state::World& world = vm.store.world();
                  RECK2_CHECK(t, world.set_object(500, row(CKCID_LEVEL, "Level")));
                  RECK2_CHECK(t, world.set_object(501, reck2::state::ObjectRow{}));
                  context.sync();
                  RECK2_CHECK(t, ctx->GetObject(500) == owner && owner->GetClassID() == CKCID_LEVEL);
                  RECK2_CHECK(t, owner->GetName() == world.object(500)->name->c_str() && owner->IsVisible());
                  RECK2_CHECK(t, ctx->GetObject(501) == nullptr && ctx->GetObject(0) == nullptr);
                  RECK2_CHECK(t, CKIsChildClassOf(owner, CKCID_BEOBJECT) && !CKIsChildClassOf(owner, CKCID_GROUP));
                  RECK2_CHECK(t, ctx->GetObject(2001) == beh);  // a script entry's own handle

                  RECK2_CHECK(t, CKCloseContext(ctx) == CK_OK);
              });

    suite.run("GetTarget reads the target parameter, GetInputParameterObject the input; the target's class must fit",
              [](reck2::test::Suite& t) {
                  CKContext* ctx = nullptr;
                  if (!RECK2_CHECK(t, CKCreateContext(&ctx, nullptr, 0, 0) == CK_OK && ctx)) return;
                  reck2::ck::Context& context = reck2::ck::context_of(*ctx);
                  reck2::vm::Vm& vm = context.vm();
                  pg::Module& m = vm.module;
                  reck2::state::World& world = vm.store.world();
                  world.set_object(600, row(CKCID_LEVEL, "Level"));
                  world.set_object(601, row(CKCID_BEOBJECT, "Thing"));

                  // A block whose target (a Level) and input 0 (a Behavioral
                  // Object) each take the CK_ID of a local; output 0 takes one.
                  const pg::BehaviorId b = m.new_behavior("Block");
                  const pg::ParamInId target = m.new_param_in(LevelType, "Target");
                  const pg::ParamInId in = m.new_param_in(BeObjectType, "Object");
                  const pg::ParamId out = m.new_param(pg::ParamClass::Out, BeObjectType, "Found");
                  pg::Behavior& beh = *m.behavior_mut(b);
                  beh.object_id = 2101;
                  beh.target = target;
                  beh.input_params = {in};
                  beh.output_params = {out};
                  vm.objects[2101] = {b, nullptr};
                  const pg::ParamId target_id = id_local(vm, b, 2102, LevelType);
                  const pg::ParamId in_id = id_local(vm, b, 2103, BeObjectType);
                  for (const auto& [p, id, source] :
                       {std::tuple{target, 2104u, target_id}, std::tuple{in, 2105u, in_id}}) {
                      m.param_in_mut(p)->object_id = id;
                      m.param_in_mut(p)->owner = b;
                      m.param_in_mut(p)->source = source;
                      vm.objects[id] = {p, nullptr};
                  }
                  m.param_mut(out)->object_id = 2106;
                  m.param_mut(out)->owner = b;
                  vm.objects[2106] = {out, nullptr};
                  vm.store.sync(m, [&vm](pg::ParamId, const pg::Param& p) { return vm.types.initial_value(p.type); });
                  context.sync();
                  put_id(vm, target_id, 600);
                  put_id(vm, in_id, 601);

                  CKBehavior* h = context.behavior(b);
                  CKObject* level = ctx->GetObject(600);
                  CKObject* thing = ctx->GetObject(601);
                  RECK2_CHECK(t, level && thing && level != thing);
                  RECK2_CHECK(t, h->GetTarget() == level);
                  RECK2_CHECK(t, h->GetInputParameterObject(0) == thing);
                  RECK2_CHECK(t, h->SetOutputParameterObject(0, thing) == CK_OK);
                  RECK2_CHECK(t, h->GetOutputParameterObject(0) == thing);
                  RECK2_CHECK(t, h->GetOutputParameter(0)->GetValueObject() == thing);

                  // A Behavioral Object is no Level: CK's GetTarget gives NULL.
                  put_id(vm, target_id, 601);
                  RECK2_CHECK(t, h->GetTarget() == nullptr);

                  RECK2_CHECK(t, CKCloseContext(ctx) == CK_OK);
              });

    suite.run("entity transforms: children follow their parent, keep_children and DONTUPDATEFROMPARENT, "
              "positions relative to the parent, one handle, Show, restore",
              [](reck2::test::Suite& t) {
                  CKContext* ctx = nullptr;
                  if (!RECK2_CHECK(t, CKCreateContext(&ctx, nullptr, 0, 0) == CK_OK && ctx)) return;
                  reck2::ck::Context& context = reck2::ck::context_of(*ctx);
                  reck2::vm::Vm& vm = context.vm();
                  reck2::state::World& world = vm.store.world();
                  // a (root, scaled by 2) has children b and d; b has child
                  // c; d is not updated from its parent. A child's world
                  // translation is its local one scaled by 2 plus a's.
                  for (std::uint32_t id : {810u, 811u, 812u, 813u})
                      world.set_object(id, row(CKCID_3DENTITY, "Frame"));
                  reck2::state::EntityRow e = entity(1, 0, 0, 1, 0, 0, 0, {811, 813});
                  scale(e.world, 2);
                  scale(e.local, 2);
                  world.set_entity(810, e);
                  e = entity(1, 4, 0, 0, 2, 0, 810, {812});
                  scale(e.world, 2);
                  world.set_entity(811, e);
                  e = entity(1, 4, 8, 0, 0, 4, 811, {});
                  scale(e.world, 2);
                  world.set_entity(812, e);
                  reck2::state::EntityRow d = entity(8, 8, 8, 7, 8, 8, 810, {});
                  d.moveable_flags = VX_MOVEABLE_DONTUPDATEFROMPARENT;
                  world.set_entity(813, d);

                  // b owns a script: the messages, its target and GetObject
                  // all reach the one handle, so GetPosition's pointer
                  // compare with the parent holds.
                  const pg::BehaviorId script = vm.module.new_behavior("Script");
                  vm.module.behavior_mut(script)->object_id = 2201;
                  vm.module.behavior_mut(script)->owner_object = 811;
                  vm.objects[2201] = {script, nullptr};
                  vm.store.sync(vm.module);
                  context.sync();
                  const reck2::state::Store saved = vm.store;
                  const CKMessageType types[] = {5};
                  context.set_last_frame_messages(811, types);
                  auto* a = static_cast<CK3dEntity*>(ctx->GetObject(810));
                  auto* b = static_cast<CK3dEntity*>(context.behavior(script)->GetTarget());
                  auto* c = static_cast<CK3dEntity*>(ctx->GetObject(812));
                  if (!RECK2_CHECK(t, a && b && c && b == ctx->GetObject(811))) return;
                  RECK2_CHECK(t, b->GetLastFrameMessageCount() == 1 && b->GetParent() == a);
                  RECK2_CHECK(t, a->GetChildrenCount() == 2 && a->GetChild(0) == b && b->GetChild(0) == c);
                  const VxMatrix* b_world = &b->GetWorldMatrix();

                  // Children (and theirs) follow, a grandchild's valid
                  // inverse goes; d does not follow.
                  const auto inverse_valid = [&world](std::uint32_t id) {
                      return (world.entity(id)->moveable_flags & VX_MOVEABLE_INVERSEWORLDMATVALID) != 0;
                  };
                  c->GetInverseWorldMatrix();
                  VxVector p(16, 0, 0);
                  a->SetPosition(&p);
                  RECK2_CHECK(t, translates(b->GetWorldMatrix(), 16, 4, 0));
                  RECK2_CHECK(t, translates(c->GetWorldMatrix(), 16, 4, 8) && !inverse_valid(812));
                  RECK2_CHECK(t, translates(world.entity(813)->world, 8, 8, 8));
                  RECK2_CHECK(t, (world.entity(812)->moveable_flags & VX_MOVEABLE_HASMOVED) &&
                                     !(world.entity(813)->moveable_flags & VX_MOVEABLE_HASMOVED));

                  // b placed relative to a (TT Extra's call): a's Transform
                  // gives its world position, its local one comes from a's
                  // inverse, filled now; c follows b.
                  RECK2_CHECK(t, !inverse_valid(810));
                  p = VxVector(4, 1, 0);
                  b->SetPosition(&p, a);
                  RECK2_CHECK(t, inverse_valid(810) && translates(b->GetWorldMatrix(), 24, 2, 0));
                  b->GetPosition(&p, a);  // relative to the parent: the local matrix
                  RECK2_CHECK(t, p.x == 4 && p.y == 1 && p.z == 0);
                  RECK2_CHECK(t, translates(c->GetWorldMatrix(), 24, 2, 8));

                  // keep_children: a's valid inverse is patched, the children
                  // stay where they are in the world, b's local matrix
                  // changes, d's does not.
                  p = VxVector(32, 0, 0);
                  a->SetPosition(&p, nullptr, TRUE);
                  RECK2_CHECK(t, translates(b->GetWorldMatrix(), 24, 2, 0));
                  RECK2_CHECK(t, translates(b->GetLocalMatrix(), -4, 1, 0));
                  RECK2_CHECK(t, translates(c->GetWorldMatrix(), 24, 2, 8));
                  RECK2_CHECK(t, translates(world.entity(813)->local, 7, 8, 8));
                  b->GetPosition(&p);
                  RECK2_CHECK(t, p.x == 24 && p.y == 2 && p.z == 0);

                  // keep_children with the mover's inverse not valid: it is
                  // filled from the new world matrix before c's local one.
                  RECK2_CHECK(t, !inverse_valid(811));
                  p = VxVector(0, 2, 0);
                  b->SetPosition(&p, nullptr, TRUE);
                  RECK2_CHECK(t, inverse_valid(811) && translates(c->GetWorldMatrix(), 24, 2, 8));
                  RECK2_CHECK(t, translates(c->GetLocalMatrix(), 12, 0, 4));

                  // Show writes the object flags (row and handle) and the
                  // moveable bits.
                  b->Show(CKHIERARCHICALHIDE);
                  RECK2_CHECK(t, b->GetObjectFlags() == CK_OBJECT_HIERACHICALHIDE);
                  RECK2_CHECK(t, world.object(811)->object_flags == CK_OBJECT_HIERACHICALHIDE);
                  const std::uint32_t shown = VX_MOVEABLE_VISIBLE | VX_MOVEABLE_HIERARCHICALHIDE;
                  RECK2_CHECK(t, (world.entity(811)->moveable_flags & shown) == VX_MOVEABLE_HIERARCHICALHIDE);

                  RECK2_CHECK(t, vm.store.restore(saved) && vm.store == saved && &b->GetWorldMatrix() == b_world);
                  RECK2_CHECK(t, translates(*b_world, 1, 4, 0));

                  RECK2_CHECK(t, CKCloseContext(ctx) == CK_OK);
              });

    suite.run("a valid inverse gets only its translation patched; a singular matrix has none, and it stays as it was",
              [](reck2::test::Suite& t) {
                  CKContext* ctx = nullptr;
                  if (!RECK2_CHECK(t, CKCreateContext(&ctx, nullptr, 0, 0) == CK_OK && ctx)) return;
                  reck2::state::World& world = reck2::ck::context_of(*ctx).vm().store.world();
                  world.set_object(800, row(CKCID_3DOBJECT, "Flat"));
                  reck2::state::EntityRow flat = entity(0, 0, 0, 0, 0, 0, 0, {});
                  flat.world.m[0][0] = flat.local.m[0][0] = 0;  // det 0
                  world.set_entity(800, flat);
                  auto* e = static_cast<CK3dEntity*>(ctx->GetObject(800));

                  // As in the original, the inverse of a singular matrix is not written: the entity's stays all zero.
                  const VxMatrix& inverse = e->GetInverseWorldMatrix();
                  RECK2_CHECK(t, inverse[0][0] == 0 && translates(inverse, 0, 0, 0));
                  VxVector p(2, 4, 8);
                  e->SetPosition(&p);
                  RECK2_CHECK(t, (world.entity(800)->moveable_flags & VX_MOVEABLE_INVERSEWORLDMATVALID) &&
                                     &e->GetInverseWorldMatrix() == &inverse);
                  RECK2_CHECK(t, inverse[0][0] == 0 && translates(inverse, 0, 0, 0));

                  RECK2_CHECK(t, CKCloseContext(ctx) == CK_OK);
              });

    suite.run("bounding boxes: a user box, a mesh's box taken when the entity is not up to date, the point without a mesh; "
              "boxes that touch, are apart, are turned",
              [](reck2::test::Suite& t) {
                  using reck2::state::Box;
                  CKContext* ctx = nullptr;
                  if (!RECK2_CHECK(t, CKCreateContext(&ctx, nullptr, 0, 0) == CK_OK && ctx)) return;
                  reck2::vm::Vm& vm = reck2::ck::context_of(*ctx).vm();
                  reck2::state::World& world = vm.store.world();
                  const Box stale{{9, 9, 9}, {8, 8, 8}};
                  const Box half{{0.5f, 0.5f, 0.5f}, {-0.5f, -0.5f, -0.5f}};
                  // Two cubes of one mesh, up to date with old boxes; a frame
                  // without a mesh; a user box turned by 45 degrees about z
                  // and scaled by sqrt 2 in x and y, so that its corners reach
                  // 1 from its center along x and y.
                  world.set_object(820, row(CKCID_MESH, "Cube mesh"));
                  world.set_mesh(820, {{{1, 1, 1}, {-1, -1, -1}}, true});
                  for (std::uint32_t id : {821u, 822u, 823u, 824u})
                      world.set_object(id, row(CKCID_3DOBJECT, "Object"));
                  reck2::state::EntityRow e = entity(0, 0, 0, 0, 0, 0, 0, {});
                  e.local_box = e.world_box = stale;
                  e.moveable_flags = VX_MOVEABLE_BOXVALID;
                  world.set_entity(823, e);
                  e.mesh = 820;
                  e.moveable_flags = VX_MOVEABLE_UPTODATE;
                  world.set_entity(821, e);
                  world.set_entity(822, e);
                  e.moveable_flags = VX_MOVEABLE_USERBOX;
                  e.local_box = half;
                  e.world.m[0][1] = 1;
                  e.world.m[1][0] = -1;
                  world.set_entity(824, e);
                  const reck2::state::Store saved = vm.store;
                  const auto object = [ctx](CK_ID id) { return static_cast<CK3dEntity*>(ctx->GetObject(id)); };
                  const auto place = [&](CK_ID id, float x, float y) {
                      const VxVector p(x, y, 0);
                      object(id)->SetPosition(&p);
                  };
                  const auto is = [&](CK_ID id, bool local, const Box& box) {
                      return std::memcmp(&object(id)->GetBoundingBox(local), &box, sizeof box) == 0;
                  };
                  const auto has = [&](CK_ID id, std::uint32_t flag) {
                      return (world.entity(id)->moveable_flags & flag) != 0;
                  };

                  // Up to date, the mesh too: nothing is done. Moved: the
                  // mesh's box, up to date again.
                  const VxBbox* address = &object(821)->GetBoundingBox(TRUE);
                  RECK2_CHECK(t, is(821, true, stale) && is(821, false, stale) && !has(821, VX_MOVEABLE_BOXVALID));
                  place(821, 4, 0);
                  RECK2_CHECK(t, is(821, false, {{5, 1, 1}, {3, -1, -1}}) && is(821, true, {{1, 1, 1}, {-1, -1, -1}}));
                  RECK2_CHECK(t, has(821, VX_MOVEABLE_UPTODATE) && has(821, VX_MOVEABLE_BOXVALID));
                  // No mesh: the point of the position.
                  place(823, 2, 4);
                  RECK2_CHECK(t, is(823, false, {{2, 4, 0}, {2, 4, 0}}) && is(823, true, Box{}));
                  RECK2_CHECK(t, !has(823, VX_MOVEABLE_BOXVALID));
                  // A user box: kept, whatever the mesh's.
                  place(824, 2, 0);
                  RECK2_CHECK(t, is(824, false, {{3, 1, 0.5f}, {1, -1, -0.5f}}) && is(824, true, half));
                  RECK2_CHECK(t, has(824, VX_MOVEABLE_BOXVALID) && !has(824, VX_MOVEABLE_UPTODATE));

                  auto* collision = static_cast<CKCollisionManager*>(ctx->GetManagerByGuid(COLLISION_MANAGER_GUID));
                  if (!RECK2_CHECK(t, collision != nullptr)) return;
                  const auto meet = [&](CK_ID a, CK_ID b) {
                      return collision->BoxBoxIntersection(object(a), FALSE, TRUE, object(b), FALSE, TRUE) != FALSE;
                  };
                  place(821, 0, 0);
                  place(822, 2, 0);
                  RECK2_CHECK(t, meet(821, 822) && meet(822, 821));  // touching
                  place(822, 2.5f, 0);
                  RECK2_CHECK(t, !meet(821, 822));
                  // The turned box: its corner reaches into the cube where its
                  // side would not (1.75 > 1 + sqrt(1/2)); past the cube's edge
                  // only its own axis tells them apart, the world boxes meet.
                  place(824, 1.75f, 0);
                  RECK2_CHECK(t, meet(821, 824) && meet(824, 821));
                  place(824, 1.75f, 1.75f);
                  RECK2_CHECK(t, !meet(821, 824) && !meet(824, 821));

                  // Restore: the mesh record comes back too, the box stays
                  // where it is.
                  world.set_mesh(820, {half, true});
                  RECK2_CHECK(t, vm.store.restore(saved) && vm.store == saved);
                  RECK2_CHECK(t, &object(821)->GetBoundingBox(TRUE) == address && is(821, true, stale));
                  world.entity(821)->world_box = half;
                  RECK2_CHECK(t, !(vm.store == saved));

                  RECK2_CHECK(t, CKCloseContext(ctx) == CK_OK);
              });

    suite.run("groups and arrays: member order, the two integer extensions, the sorted column, a text",
              [](reck2::test::Suite& t) {
                  CKContext* ctx = nullptr;
                  if (!RECK2_CHECK(t, CKCreateContext(&ctx, nullptr, 0, 0) == CK_OK && ctx)) return;
                  reck2::ck::Context& context = reck2::ck::context_of(*ctx);
                  reck2::vm::Vm& vm = context.vm();
                  reck2::state::World& world = vm.store.world();

                  // The members in their order (Get Nearest In Group keeps the
                  // first of equals); one known absent, a state of reCK2's own
                  // record (CK removes a deleted member; spec 8.6).
                  world.set_object(900, row(CKCID_GROUP, "Hit frames"));
                  world.set_object(901, row(CKCID_BEOBJECT, "One"));
                  world.set_object(902, row(CKCID_BEOBJECT, "Two"));
                  world.set_object(903, reck2::state::ObjectRow{});
                  world.set_group(900, {{902, 901, 903}});
                  auto* group = static_cast<CKGroup*>(ctx->GetObject(900));
                  if (!RECK2_CHECK(t, group && group->GetClassID() == CKCID_GROUP)) return;
                  RECK2_CHECK(t, group->GetObjectCount() == 3);
                  RECK2_CHECK(t, group->GetObject(0) == ctx->GetObject(902));
                  RECK2_CHECK(t, group->GetObject(1) == ctx->GetObject(901));
                  RECK2_CHECK(t, group->GetObject(2) == nullptr && group->GetObject(3) == nullptr);

                  // An int column, sorted on, and a string column; two rows.
                  world.set_object(910, row(CKCID_DATAARRAY, "Cells"));
                  reck2::state::ArrayRow cells;
                  cells.column_types = {CKARRAYTYPE_INT, CKARRAYTYPE_STRING};
                  cells.cells = {{0, 0}, {0, 0}};
                  cells.texts = {{std::nullopt, "abc"}, {std::nullopt, std::nullopt}};
                  cells.order = true;
                  RECK2_CHECK(t, world.set_array(910, cells));
                  auto* array = static_cast<CKDataArray*>(ctx->GetObject(910));
                  if (!RECK2_CHECK(t, array && array->GetColumnType(1) == CKARRAYTYPE_STRING)) return;
                  RECK2_CHECK(t, array->GetElement(2, 0) == nullptr && array->GetColumnType(2) == 0);

                  const CKDataRow* line = array->GetRow(0);
                  RECK2_CHECK(t, line && line->Size() == 2 && (*line)[0] == 0 &&
                                     std::strcmp(reinterpret_cast<const char*>((*line)[1]), "abc") == 0);
                  RECK2_CHECK(t, !array->GetRow(2) && !array->GetRow(-1));

                  // A value of 4 bytes, all ones: zero-extended into the word
                  // from a parameter (which clears the sort), sign-extended
                  // from a text (which does not).
                  const pg::BehaviorId b = vm.module.new_behavior("Set Cell");
                  vm.module.behavior_mut(b)->object_id = 2301;
                  vm.objects[2301] = {b, nullptr};
                  const pg::ParamId value = id_local(vm, b, 2302, BeObjectType);
                  vm.store.sync(vm.module, [&vm](pg::ParamId, const pg::Param& p) {
                      return vm.types.initial_value(p.type);
                  });
                  context.sync();
                  put_id(vm, value, 0xffffffffu);
                  RECK2_CHECK(t, array->SetElementStringValue(1, 0, "-1"));
                  RECK2_CHECK(t, *array->GetElement(1, 0) == ~CKUINTPTR{0} && world.array(910)->order);
                  RECK2_CHECK(t, array->SetElementValueFromParameter(0, 0, context.param(value)));
                  RECK2_CHECK(t, *array->GetElement(0, 0) == 0xffffffffu && !world.array(910)->order);

                  // A text: the cell's own copy (state_test has the copy and
                  // restore rules).
                  RECK2_CHECK(t, array->SetElementStringValue(0, 1, "xyz"));
                  RECK2_CHECK(t, std::strcmp(reinterpret_cast<const char*>(*array->GetElement(0, 1)), "xyz") == 0);

                  RECK2_CHECK(t, CKCloseContext(ctx) == CK_OK);
              });

    suite.run("managers: one table by GUID; the TT time is the store's around every block call; IsKeyDown reads "
              "the fed key bytes",
              [](reck2::test::Suite& t) {
                  CKContext* ctx = nullptr;
                  if (!RECK2_CHECK(t, CKCreateContext(&ctx, nullptr, 0, 0) == CK_OK && ctx)) return;
                  reck2::ck::Context& context = reck2::ck::context_of(*ctx);
                  reck2::vm::Vm& vm = context.vm();
                  reck2::state::World& world = vm.store.world();

                  // The table: the context's managers, NULL for a GUID nobody
                  // registered; a second manager of a GUID is refused and the
                  // first stays.
                  CKBaseManager* tt = ctx->GetManagerByGuid(TT_TIME_MANAGER_GUID);
                  RECK2_CHECK(t, tt && ctx->GetManagerByGuid(PARAMETER_MANAGER_GUID) == ctx->GetParameterManager());
                  RECK2_CHECK(t, ctx->GetManagerByGuid(INPUT_MANAGER_GUID) != nullptr);
                  RECK2_CHECK(t, ctx->GetManagerByGuid(CKGUID(1, 2)) == nullptr);
                  {
                      TimeManager second(ctx);
                      RECK2_CHECK(t, ctx->RegisterNewManager(&second) == CKERR_ALREADYPRESENT);
                      RECK2_CHECK(t, ctx->GetManagerByGuid(TT_TIME_MANAGER_GUID) == tt);
                  }
                  RECK2_CHECK(t, ctx->RegisterNewManager(nullptr) == CKERR_INVALIDPARAMETER);

                  // TT_Timer's calls, one per block call, with a frame time of
                  // 1/2; the store's pair after each.
                  const pg::BehaviorId b = vm.module.new_behavior("TT_Timer");
                  vm.module.behavior_mut(b)->kind = pg::BehaviorKind::Function;
                  vm.module.behavior_mut(b)->object_id = 2401;
                  vm.objects[2401] = {b, nullptr};
                  vm.store.sync(vm.module);
                  context.sync();
                  vm.interp.set_delta_time(0.5f);
                  reck2::interp::BlockContext block(vm.interp, b);
                  const auto call = [&](CKBEHAVIORFCT f) { context.kernel(f)(block); };
                  const auto is = [&](bool timing, float time) { return world.tt_time() == reck2::state::TtTime{timing, time}; };
                  RECK2_CHECK(t, is(true, 0));  // the manager's constructor's pair
                  call(tt_elapse);
                  RECK2_CHECK(t, is(true, 0.5f));
                  call(tt_pause);
                  call(tt_elapse);
                  RECK2_CHECK(t, is(false, 0.5f));
                  call(tt_play);
                  call(tt_elapse);
                  RECK2_CHECK(t, is(true, 1));
                  call(tt_reset);
                  RECK2_CHECK(t, is(true, 0));

                  // A pair fed from outside is what the next call sees.
                  world.tt_time() = {false, 4};
                  call(tt_elapse);
                  RECK2_CHECK(t, is(false, 4));

                  // Keys: KS_PRESSED in the fed byte; a key code of 256 or
                  // more is not down and needs no byte.
                  auto* input = static_cast<CKInputManager*>(ctx->GetManagerByGuid(INPUT_MANAGER_GUID));
                  world.set_key(30, KS_PRESSED);
                  world.set_key(31, 0);
                  RECK2_CHECK(t, input->IsKeyDown(30) && !input->IsKeyDown(31) && !input->IsKeyDown(256));

                  // Restore: the next call starts from the restored pair; the
                  // key bytes come back too.
                  world.tt_time() = {true, 2};
                  const reck2::state::Store saved = vm.store;
                  call(tt_elapse);
                  world.set_key(30, 0);
                  RECK2_CHECK(t, is(true, 2.5f) && !(vm.store == saved));
                  RECK2_CHECK(t, vm.store.restore(saved) && vm.store == saved && input->IsKeyDown(30));
                  call(tt_elapse);
                  RECK2_CHECK(t, is(true, 2.5f));

                  RECK2_CHECK(t, CKCloseContext(ctx) == CK_OK);
              });

    return suite.finish();
}
