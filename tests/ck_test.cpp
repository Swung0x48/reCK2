// The handle layer (docs/impl/n1-handles.md H3 to H7): CKCreateContext gives
// a reCK2 context behind a CKContext, a handle reaches its entry by its CK_ID
// through its own context, a compiled block's function runs through the
// handle on the VM's store, the parameter handles follow the field rule, a
// block is built from a prototype as CK builds it, and a load callback
// gives a block its function and retypes its inputs.
// The CK_IDs and names are made up.

#include <cstring>
#include <memory>
#include <string>

#include "reck2/ck/blocks.hpp"
#include "reck2/ck/context.hpp"
#include "reck2/program/edit.hpp"
#include "reck2/program/flags.hpp"
#include "reck2/state/edits.hpp"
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
                  vm.store.set_io(in, pg::object_flags::IoActive);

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

    suite.run("A block built from a prototype: CK_IDs in creation order and CK's quirks (InitFromPrototype)",
              [](reck2::test::Suite& t) {
                  CKContext* ctx = nullptr;
                  if (!RECK2_CHECK(t, CKCreateContext(&ctx, nullptr, 0, 0) == CK_OK && ctx)) return;
                  reck2::ck::Context& context = reck2::ck::context_of(*ctx);
                  reck2::vm::Vm& vm = context.vm();
                  namespace pg = reck2::program;
                  const pg::Module& m = vm.module;

                  // No compiled block has this GUID (no declaration: version
                  // 0x10000); three parameters have a type CK does not know.
                  const CKGUID unknown(0x1234, 0x5678);
                  std::unique_ptr<CKBehaviorPrototype> proto(CreateCKBehaviorPrototype("Made"));
                  proto->SetGuid(CKGUID(0xaaaa, 0xbbbb));
                  proto->DeclareInput("In");
                  proto->DeclareOutput("Out");
                  proto->DeclareInParameter("A", CKPGUID_INT, "5");
                  proto->DeclareInParameter("Gone", unknown);
                  proto->DeclareOutParameter("R", CKPGUID_FLOAT, "1.5");
                  proto->DeclareOutParameter("Untyped", unknown);
                  proto->DeclareLocalParameter("Lost", unknown);
                  proto->DeclareSetting("S", CKPGUID_INT, " +7");

                  CKBehavior* beh = context.create_behavior(nullptr);
                  if (!RECK2_CHECK(t, beh && beh->GetID() == 1)) return;
                  if (!RECK2_CHECK(t, beh->InitFromPrototype(proto.get()) == CK_OK)) return;
                  const pg::Behavior& b = *m.behavior(m.as_behavior(*context.entry_of(*beh)));

                  // Each object takes the next CK_ID as InitFromPrototype creates
                  // it; an input or local parameter of an unknown type is not
                  // created, an output parameter is, without a type.
                  if (!RECK2_CHECK(t, b.inputs.size() == 1 && b.outputs.size() == 1 && b.input_params.size() == 1 &&
                                          b.output_params.size() == 2 && b.local_params.size() == 1))
                      return;
                  RECK2_CHECK(t, m.io(b.inputs[0])->object_id == 2 && m.io(b.outputs[0])->object_id == 3);
                  RECK2_CHECK(t, m.param_in(b.input_params[0])->object_id == 4);
                  RECK2_CHECK(t, m.param(b.output_params[0])->object_id == 5 && m.param(b.output_params[1])->object_id == 6);
                  RECK2_CHECK(t, m.param(b.local_params[0])->object_id == 7 && vm.last_object_id == 7);
                  RECK2_CHECK(t, *m.param(b.local_params[0])->name == "S");
                  RECK2_CHECK(t, m.param(b.output_params[1])->type == pg::Guid{});
                  RECK2_CHECK(t, vm.store.value(b.output_params[1])->empty());

                  // Output and local defaults are written (the text through the
                  // type's string function), and a setting gets no settings flag.
                  float r = 0.0f;
                  int s = 0;
                  RECK2_CHECK(t, beh->GetOutputParameterValue(0, &r) == CK_OK && r == 1.5f);
                  RECK2_CHECK(t, beh->GetLocalParameterValue(0, &s) == CK_OK && s == 7);
                  RECK2_CHECK(t, (m.param(b.local_params[0])->object_flags & CK_PARAMETEROUT_SETTINGS) == 0);

                  RECK2_CHECK(t, m.prototype(b.prototype)->version == 0x10000);
                  RECK2_CHECK(t, context.callback_mask(b.binding) == CKDWORD(CKCB_BEHAVIORALL));
                  RECK2_CHECK(t, context.check_fields().differing == 0);

                  RECK2_CHECK(t, CKCloseContext(ctx) == CK_OK);
              });

    suite.run("The compiled blocks' prototypes come with the context; a new instance takes their defaults",
              [](reck2::test::Suite& t) {
                  CKContext* ctx = nullptr;
                  if (!RECK2_CHECK(t, CKCreateContext(&ctx, nullptr, 0, 0) == CK_OK && ctx)) return;
                  reck2::ck::Context& context = reck2::ck::context_of(*ctx);
                  RECK2_CHECK(t, context.prototypes().size() == reck2::ck::real_blocks().size());
                  const auto build = [&context](CKGUID guid) -> CKBehavior* {
                      const reck2::ck::Declared* d = context.prototype(guid);
                      CKBehavior* beh = d ? context.create_behavior(nullptr) : nullptr;
                      return beh && beh->InitFromPrototype(d->prototype.get()) == CK_OK ? beh : nullptr;
                  };

                  // Switch On Parameter's setting "Float epsilon" is "0.001f".
                  CKBehavior* sop = build(CKGUID(0x4c42aace, 0x1da45635));
                  float epsilon = 0.0f;
                  RECK2_CHECK(t, sop && sop->GetLocalParameterValue(0, &epsilon) == CK_OK && epsilon == 0.001f);

                  // Streaming Event: output "-1", local "0", version 2.0 from its declaration.
                  CKBehavior* se = build(CKGUID(0x1f0b52bf, 0x4c3342dd));
                  int last = 0, bits = 1;
                  RECK2_CHECK(t, se && se->GetOutputParameterValue(0, &last) == CK_OK && last == -1);
                  RECK2_CHECK(t, se && se->GetLocalParameterValue(0, &bits) == CK_OK && bits == 0);
                  if (se) {
                      const reck2::program::Module& m = context.vm().module;
                      const auto b = m.as_behavior(*context.entry_of(*se));
                      RECK2_CHECK(t, m.prototype(m.behavior(b)->prototype)->version == 0x20000);
                  }

                  // Delayer's Elapsed Time is a Time, read as sscanf "%fm %fs %fms" reads it.
                  CKBehavior* delayer = build(CKGUID(0x15d472a5, 0x3bea409f));
                  CKParameterOut* elapsed = delayer ? delayer->GetOutputParameter(0) : nullptr;
                  float ms = 0.0f;
                  RECK2_CHECK(t, elapsed && elapsed->SetStringValue("1m 2s 3ms") == 0 && elapsed->GetValue(&ms) == CK_OK &&
                                     ms == 62003.0f);
                  RECK2_CHECK(t, elapsed && elapsed->SetStringValue("4m x") == 0 && elapsed->GetValue(&ms) == CK_OK &&
                                     ms == 240000.0f);

                  RECK2_CHECK(t, CKCloseContext(ctx) == CK_OK);
              });

    suite.run("Load callbacks: Counter takes its function by version, Interpolator by its output's type, "
              "Linear Progression by its setting",
              [](reck2::test::Suite& t) {
                  namespace pg = reck2::program;
                  CKContext* ctx = nullptr;
                  if (!RECK2_CHECK(t, CKCreateContext(&ctx, nullptr, 0, 0) == CK_OK && ctx)) return;
                  reck2::ck::Context& context = reck2::ck::context_of(*ctx);
                  reck2::vm::Vm& vm = context.vm();
                  const auto build = [&context](CKGUID guid) -> CKBehavior* {
                      const reck2::ck::Declared* d = context.prototype(guid);
                      CKBehavior* beh = d ? context.create_behavior(nullptr) : nullptr;
                      return beh && beh->InitFromPrototype(d->prototype.get()) == CK_OK ? beh : nullptr;
                  };
                  const auto name_of = [&context](CKBehavior* beh, CKGUID guid) -> std::string {
                      const reck2::ck::NamedFunction* n =
                          reck2::ck::named_function(*context.prototype(guid)->block, beh->GetFunction());
                      return n ? n->name : "";
                  };

                  // A Counter saved at version 1.0 gets the old function, and
                  // the prototype's one back at version 2.0.
                  const CKGUID counter_guid(0x998f000f, 0xf000f899);
                  CKBehavior* counter = build(counter_guid);
                  if (!RECK2_CHECK(t, counter != nullptr)) return;
                  const auto counter_entry = vm.module.as_behavior(*context.entry_of(*counter));
                  pg::set_version(vm.module, counter_entry, 0x10000);
                  RECK2_CHECK(t, counter->GetVersion() == 0x10000);
                  RECK2_CHECK(t, counter->CallCallbackFunction(CKM_BEHAVIORLOAD) == CKBR_OK);
                  RECK2_CHECK(t, name_of(counter, counter_guid) == "Counter");
                  RECK2_CHECK(t, vm.module.behavior(counter_entry)->function.host != 0);
                  pg::set_version(vm.module, counter_entry, 0x20000);
                  counter->CallCallbackFunction(CKM_BEHAVIORLOAD);
                  RECK2_CHECK(t, name_of(counter, counter_guid) == "CounterV2");
                  RECK2_CHECK(t, vm.module.behavior(counter_entry)->function.host == 0);

                  // An Interpolator whose output became a Vector: InterpolatorVector,
                  // and A and B become Vectors, which their handles show at once.
                  const CKGUID interpolator_guid(0x35503950, 0x2dde7a65);
                  CKBehavior* interpolator = build(interpolator_guid);
                  if (!RECK2_CHECK(t, interpolator != nullptr)) return;
                  const pg::Behavior& b = *vm.module.behavior(vm.module.as_behavior(*context.entry_of(*interpolator)));
                  reck2::state::set_param_type(vm.module, vm.store, vm.types, b.output_params[0],
                                               {CKPGUID_VECTOR.d1, CKPGUID_VECTOR.d2});
                  context.sync();
                  RECK2_CHECK(t, name_of(interpolator, interpolator_guid) == "InterpolatorFloat");
                  interpolator->CallCallbackFunction(CKM_BEHAVIORLOAD);
                  RECK2_CHECK(t, name_of(interpolator, interpolator_guid) == "InterpolatorVector");
                  RECK2_CHECK(t, interpolator->GetInputParameter(0)->GetGUID() == CKPGUID_VECTOR);
                  RECK2_CHECK(t, interpolator->GetInputParameter(1)->GetGUID() == CKPGUID_VECTOR);
                  RECK2_CHECK(t, interpolator->GetInputParameter(2)->GetGUID() == CKPGUID_PERCENTAGE);
                  RECK2_CHECK(t, context.check_fields().differing == 0);

                  // A Linear Progression that is not time based counts frames:
                  // its callback renames and retypes input 0 and output 0.
                  const CKGUID progression_guid(0xfff45680, 0xaa512a39);
                  CKBehavior* progression = build(progression_guid);
                  if (!RECK2_CHECK(t, progression != nullptr)) return;
                  const CKBOOL time_based = FALSE;
                  RECK2_CHECK(t, progression->SetLocalParameterValue(0, &time_based) == CK_OK);
                  progression->CallCallbackFunction(CKM_BEHAVIORLOAD);
                  RECK2_CHECK(t, name_of(progression, progression_guid) == "LinearProgression");
                  CKParameterIn* frames = progression->GetInputParameter(0);
                  CKParameterOut* current = progression->GetOutputParameter(0);
                  RECK2_CHECK(t, std::strcmp(frames->GetName(), "Number of Frame") == 0);
                  RECK2_CHECK(t, frames->GetGUID() == CKPGUID_INT);
                  RECK2_CHECK(t, std::strcmp(current->GetName(), "Current Frame") == 0);
                  RECK2_CHECK(t, current->GetGUID() == CKPGUID_INT);
                  RECK2_CHECK(t, context.check_fields().differing == 0);

                  // No message reaches a callback whose mask lacks it: a block
                  // never bound in this context has none.
                  const auto bare = vm.module.new_behavior("Bare");
                  pg::use_function(vm.module, bare);
                  vm.module.behavior_mut(bare)->callback = vm.module.behavior(counter_entry)->callback;
                  vm.module.behavior_mut(bare)->object_id = 9000;
                  vm.objects[9000] = {bare, nullptr};
                  RECK2_CHECK(t, context.call_callback(bare, CKM_BEHAVIORLOAD) == CK_OK);
                  RECK2_CHECK(t, vm.module.behavior(bare)->function == pg::Kernel{});

                  RECK2_CHECK(t, CKCloseContext(ctx) == CK_OK);
              });

    return suite.finish();
}
