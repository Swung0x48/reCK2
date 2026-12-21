// The world area through the handle layer (docs/spec/graph-bytecode.md 8.6;
// docs/impl/n2-world.md W3): one handle per CK_ID, the three states of a
// CK_ID behind CKContext::GetObject, and the members that take an object
// from a parameter. The CK_IDs and names are made up.

#include <csignal>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <tuple>

#include "reck2/ck/context.hpp"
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

void put_id(reck2::vm::Vm& vm, pg::ParamId p, std::uint32_t id) {
    std::uint8_t bytes[4];
    std::memcpy(bytes, &id, 4);
    vm.store.set_value_raw(p, bytes);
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

    return suite.finish();
}
