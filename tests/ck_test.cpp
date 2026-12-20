// The handle layer (docs/impl/n1-handles.md H3, H4, H5): CKCreateContext gives
// a reCK2 context behind a CKContext, a handle reaches its entry by its CK_ID
// through its own context, a compiled block's function runs through the
// handle on the VM's store, and the parameter handles follow the field rule.
// The CK_IDs and names are made up.

#include <cstring>
#include <memory>

#include "reck2/ck/blocks.hpp"
#include "reck2/ck/context.hpp"
#include "reck2/program/flags.hpp"
#include "test.hpp"

int main() {
    reck2::test::Suite suite;

    suite.run("CKCreateContext gives a reCK2 context; a handle reaches its entry through m_Context and m_ID",
              [](reck2::test::Suite& t) {
                  CKContext* ctx = nullptr;
                  if (!RECK2_CHECK(t, CKCreateContext(&ctx, nullptr, 0, 0) == CK_OK && ctx)) return;
                  reck2::ck::Context& context = reck2::ck::context_of(*ctx);
                  reck2::vm::Vm& vm = context.vm();
                  const auto entry = vm.module.new_behavior("Switch");
                  vm.module.behavior_mut(entry)->object_id = 1201;

                  // No handle until the object table has the entry in its CK_ID's row.
                  RECK2_CHECK(t, context.behavior(entry) == nullptr);
                  vm.objects[1201] = {entry, nullptr};

                  CKBehavior* beh = context.behavior(entry);
                  if (!RECK2_CHECK(t, beh != nullptr)) return;
                  RECK2_CHECK(t, beh->GetID() == 1201);
                  RECK2_CHECK(t, beh->GetCKContext() == ctx);
                  RECK2_CHECK(t, std::strcmp(beh->GetName(), "Switch") == 0);
                  RECK2_CHECK(t, beh->GetClassID() == CKCID_BEHAVIOR);
                  RECK2_CHECK(t, context.entry_of(*beh) == reck2::program::Ref(entry));

                  // One handle per CK object: asking again gives the same one,
                  // and an object that merely carries the same CK_ID is not it.
                  RECK2_CHECK(t, context.behavior(entry) == beh);
                  {
                      CKBehavior stranger(ctx, nullptr);
                      stranger.m_ID = 1201;
                      RECK2_CHECK(t, !context.entry_of(stranger));
                  }

                  // The handle goes with its row (the entry freed, its CK_ID free
                  // for another object).
                  const std::weak_ptr<void> handle = vm.objects[1201].handle;
                  vm.objects.erase(1201);
                  RECK2_CHECK(t, handle.expired());

                  RECK2_CHECK(t, CKCloseContext(ctx) == CK_OK);
              });

    suite.run("Binary Switch's own function runs as a kernel: Condition FALSE activates output 1",
              [](reck2::test::Suite& t) {
                  CKContext* ctx = nullptr;
                  if (!RECK2_CHECK(t, CKCreateContext(&ctx, nullptr, 0, 0) == CK_OK && ctx)) return;
                  reck2::ck::Context& context = reck2::ck::context_of(*ctx);
                  reck2::vm::Vm& vm = context.vm();
                  auto declared = reck2::ck::declare(reck2::ck::real_blocks()[0]);
                  if (!RECK2_CHECK(t, declared.has_value())) return;

                  // The block, its In, two outputs and Condition fed by a local.
                  namespace pg = reck2::program;
                  pg::Module& m = vm.module;
                  const pg::BehaviorId b = m.new_behavior("Binary Switch");
                  const pg::IoId in = m.new_io("In");
                  const pg::IoId yes = m.new_io("True");
                  const pg::IoId no = m.new_io("False");
                  const pg::ParamId cond = m.new_param(pg::ParamClass::Local, {}, "Value");
                  const pg::ParamInId pin = m.new_param_in({}, "Condition");
                  pg::Behavior& beh = *m.behavior_mut(b);
                  beh.kind = pg::BehaviorKind::Function;
                  beh.object_id = 1301;
                  beh.inputs = {in};
                  beh.outputs = {yes, no};
                  beh.input_params = {pin};
                  m.param_in_mut(pin)->source = cond;
                  m.param_in_mut(pin)->owner = b;
                  m.param_mut(cond)->object_id = 1302;
                  m.param_in_mut(pin)->object_id = 1303;
                  vm.objects[1301] = {b, nullptr};
                  vm.objects[1302] = {cond, nullptr};
                  vm.objects[1303] = {pin, nullptr};
                  vm.store.sync(m);
                  const std::uint8_t falsy[4] = {0, 0, 0, 0};
                  vm.store.set_value_raw(cond, falsy);
                  *vm.store.io(in) |= pg::object_flags::IoActive;

                  const reck2::interp::KernelFn kernel = context.kernel(declared->prototype->GetFunction());
                  reck2::interp::BlockContext block(vm.interp, b);
                  RECK2_CHECK(t, kernel(block) == CKBR_OK);
                  RECK2_CHECK(t, !block.is_input_active(0));
                  RECK2_CHECK(t, !block.is_output_active(0));
                  RECK2_CHECK(t, block.is_output_active(1));
                  RECK2_CHECK(t, ctx->m_BehaviorContext.Behavior == context.behavior(b));

                  RECK2_CHECK(t, CKCloseContext(ctx) == CK_OK);
              });

    suite.run("CK's own types answer through the parameter manager; parameter handles follow the field rule",
              [](reck2::test::Suite& t) {
                  CKContext* ctx = nullptr;
                  if (!RECK2_CHECK(t, CKCreateContext(&ctx, nullptr, 0, 0) == CK_OK && ctx)) return;
                  reck2::ck::Context& context = reck2::ck::context_of(*ctx);
                  reck2::vm::Vm& vm = context.vm();
                  CKParameterManager* pm = ctx->m_BehaviorContext.ParameterManager;
                  if (!RECK2_CHECK(t, pm != nullptr)) return;
                  // CKCallbackFunctions.cpp: Boolean is derived from Integer, not from Float.
                  RECK2_CHECK(t, pm->IsDerivedFrom(CKPGUID_BOOL, CKPGUID_INT));
                  RECK2_CHECK(t, !pm->IsDerivedFrom(CKPGUID_BOOL, CKPGUID_FLOAT));
                  RECK2_CHECK(t, pm->ParameterGuidToType(CKGUID(0x1234, 0x5678)) == -1);

                  // A local of a block and an input fed by it.
                  namespace pg = reck2::program;
                  pg::Module& m = vm.module;
                  const pg::Guid fl{0x47884c3f, 0x432c2c20};  // CKPGUID_FLOAT
                  const pg::BehaviorId b = m.new_behavior("Block");
                  const pg::ParamId local = m.new_param(pg::ParamClass::Local, fl, "Value");
                  const pg::ParamInId pin = m.new_param_in(fl, "Pin");
                  m.behavior_mut(b)->object_id = 1401;
                  m.param_mut(local)->object_id = 1402;
                  m.param_mut(local)->owner = b;
                  m.param_in_mut(pin)->object_id = 1403;
                  m.param_in_mut(pin)->owner = b;
                  m.param_in_mut(pin)->source = local;
                  vm.objects[1401] = {b, nullptr};
                  vm.objects[1402] = {local, nullptr};
                  vm.objects[1403] = {pin, nullptr};
                  vm.store.sync(m);

                  CKParameterIn* in = context.param_in(pin);
                  if (!RECK2_CHECK(t, in != nullptr)) return;
                  RECK2_CHECK(t, in->GetRealSource() == context.param(local));
                  RECK2_CHECK(t, in->GetGUID() == CKPGUID_FLOAT);
                  RECK2_CHECK(t, context.check_fields().differing == 0);

                  // An edit of the module: the handle follows at the next sync, not before.
                  m.param_in_mut(pin)->type = pg::Guid{0x1ad52a8e, 0x5e741920};  // CKPGUID_BOOL
                  m.param_in_mut(pin)->source = {};
                  RECK2_CHECK(t, context.check_fields().differing == 1);
                  context.sync();
                  RECK2_CHECK(t, context.check_fields().differing == 0);
                  RECK2_CHECK(t, in->GetGUID() == CKPGUID_BOOL);
                  RECK2_CHECK(t, in->GetRealSource() == nullptr);

                  // No state bit is published on a handle: the disabled bit is
                  // the store's, and one written on the handle is a difference.
                  *vm.store.param_in(pin) |= pg::object_flags::ParamDisabled;
                  RECK2_CHECK(t, context.check_fields().differing == 0);
                  in->ModifyObjectFlags(CK_PARAMETERIN_DISABLED, 0);
                  RECK2_CHECK(t, context.check_fields().differing == 1);

                  RECK2_CHECK(t, CKCloseContext(ctx) == CK_OK);
              });

    return suite.finish();
}
