// The handle layer (docs/impl/n1-handles.md H3, H4): CKCreateContext gives a
// reCK2 context behind a CKContext, a handle reaches its entry by its CK_ID
// through its own context, and a compiled block's function runs through the
// handle on the VM's store. The CK_IDs and names are made up.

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
                  RECK2_CHECK(t, reck2::ck::entry_of(*beh) == reck2::program::Ref(entry));

                  // One handle per CK object: asking again gives the same one,
                  // and an object that merely carries the same CK_ID is not it.
                  RECK2_CHECK(t, context.behavior(entry) == beh);
                  {
                      CKBehavior stranger(ctx, nullptr);
                      stranger.m_ID = 1201;
                      RECK2_CHECK(t, !reck2::ck::entry_of(stranger));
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
                  vm.objects[1301] = {b, nullptr};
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

    return suite.finish();
}
