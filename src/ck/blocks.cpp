#include "reck2/ck/blocks.hpp"

#include <algorithm>
#include <cstdint>
#include <cstring>
#include <optional>
#include <span>

// The declaration functions of the compiled sources (src/ck/CMakeLists.txt).
CKObjectDeclaration* FillBehaviorBinarySwitchDecl();
CKObjectDeclaration* FillBehaviorCounterDecl();
CKObjectDeclaration* FillBehaviorIdentityDecl();
CKObjectDeclaration* FillBehaviorNopDecl();
CKObjectDeclaration* FillBehaviorParameterSelectorDecl();
CKObjectDeclaration* FillBehaviorSequencerDecl();
CKObjectDeclaration* FillBehaviorStreamingEventDecl();
CKObjectDeclaration* FillBehaviorSwitchOnParameterDecl();
CKObjectDeclaration* FillBehaviorTestDecl();
CKObjectDeclaration* FillBehaviorThresholdDecl();

namespace reck2::ck {

namespace {

namespace pg = reck2::program;

using Bytes = std::span<const std::uint8_t>;

// What a block reads at a position, from the store and without evaluating
// anything: the bytes of an input parameter's real source, of an output or
// of a local parameter. std::nullopt when there is no such parameter or
// source, or no value.
std::optional<Bytes> value_of(vm::Vm& vm, pg::ParamId p) {
    const auto v = vm.store.value(p);
    if (!vm.module.param(p) || !v || v->empty())
        return std::nullopt;
    return Bytes(*v);
}

pg::ParamId source(vm::Vm& vm, pg::BehaviorId b, std::size_t pos) {
    const pg::Behavior& beh = *vm.module.behavior(b);
    return pos < beh.input_params.size() ? vm.interp.values().real_source(beh.input_params[pos]) : pg::ParamId{};
}

std::optional<Bytes> input(vm::Vm& vm, pg::BehaviorId b, std::size_t pos) {
    return value_of(vm, source(vm, b, pos));
}

std::optional<Bytes> output(vm::Vm& vm, pg::BehaviorId b, std::size_t pos) {
    const pg::Behavior& beh = *vm.module.behavior(b);
    return pos < beh.output_params.size() ? value_of(vm, beh.output_params[pos]) : std::nullopt;
}

std::optional<Bytes> local(vm::Vm& vm, pg::BehaviorId b, std::size_t pos) {
    const pg::Behavior& beh = *vm.module.behavior(b);
    return pos < beh.local_params.size() ? value_of(vm, beh.local_params[pos]) : std::nullopt;
}

// Every parameter in the block's lists is a live entry: GetInputParameter and
// the like give its handle, never NULL, within the count (CK takes a deleted
// parameter out of the lists; a stale entry gives NULL here).
bool params_live(vm::Vm& vm, pg::BehaviorId b) {
    const pg::Module& m = vm.module;
    const pg::Behavior& beh = *m.behavior(b);
    return std::all_of(beh.input_params.begin(), beh.input_params.end(), [&m](auto p) { return m.param_in(p); }) &&
           std::all_of(beh.output_params.begin(), beh.output_params.end(), [&m](auto p) { return m.param(p); }) &&
           std::all_of(beh.local_params.begin(), beh.local_params.end(), [&m](auto p) { return m.param(p); });
}

// A value copied whole into a variable of `size` bytes (GetValue,
// GetInputParameterValue and the like take no size) fits it; no value copies
// nothing.
bool fits(const std::optional<Bytes>& v, std::size_t size) {
    return !v || v->size() <= size;
}

bool has_nul(Bytes v) {
    return std::find(v.begin(), v.end(), std::uint8_t{0}) != v.end();
}

// The type of a live input parameter (params_live first).
pg::Guid input_type(vm::Vm& vm, pg::BehaviorId b, std::size_t pos) {
    return vm.module.param_in(vm.module.behavior(b)->input_params[pos])->type;
}

const pg::Guid Float{CKPGUID_FLOAT.d1, CKPGUID_FLOAT.d2};
const pg::Guid Bool{CKPGUID_BOOL.d1, CKPGUID_BOOL.d2};
const pg::Guid String{CKPGUID_STRING.d1, CKPGUID_STRING.d2};

// BinarySwitch.cpp BinarySwitch: Condition is copied into a CKBOOL.
bool binary_switch_ready(vm::Vm& vm, pg::BehaviorId b) {
    return fits(input(vm, b, 0), sizeof(CKBOOL));
}

// Counter.cpp CounterV2: the three inputs are copied into ints; output 0 is
// written through its GetWriteDataPtr without a test, as an int.
bool counter_ready(vm::Vm& vm, pg::BehaviorId b) {
    const std::optional<Bytes> out = output(vm, b, 0);
    return params_live(vm, b) && fits(input(vm, b, 0), sizeof(int)) && fits(input(vm, b, 1), sizeof(int)) &&
           fits(input(vm, b, 2), sizeof(int)) && out && out->size() >= sizeof(int);
}

// Identity.cpp Identity: throws unless it has as many output as input
// parameters (CK on MSVC would swallow the exception; here it is not run).
bool identity_ready(vm::Vm& vm, pg::BehaviorId b) {
    const pg::Behavior& beh = *vm.module.behavior(b);
    return params_live(vm, b) && beh.input_params.size() == beh.output_params.size();
}

// ParameterSelector.cpp ParameterSelector: for the active input i, the input
// parameter i and output parameter 0 are used without a test.
bool parameter_selector_ready(vm::Vm& vm, pg::BehaviorId b) {
    const pg::Behavior& beh = *vm.module.behavior(b);
    return params_live(vm, b) && !beh.output_params.empty() && beh.inputs.size() <= beh.input_params.size();
}

// sequencer.cpp Sequencer2: `current` is not initialised before output 0 is
// read into it.
bool sequencer_ready(vm::Vm& vm, pg::BehaviorId b) {
    const std::optional<Bytes> out = output(vm, b, 0);
    return out && out->size() == sizeof(int);
}

// StreamingEvent.cpp StreamingEventV2: one bit of an int per input; local 0
// is copied into an int, and output 0 takes an int's address as its source
// of as many bytes as it holds.
bool streaming_event_ready(vm::Vm& vm, pg::BehaviorId b) {
    return vm.module.behavior(b)->inputs.size() < 32 && fits(local(vm, b, 0), sizeof(int)) &&
           fits(output(vm, b, 0), sizeof(int));
}

// SwitchOnParameter.cpp SwitchOnParameter: the tester (input 0) and its real
// source's data are used without a test; local 0 is copied into a float. An
// input of the tester's type with a source is compared with it, its data
// used without a test: as floats (types derived from Float, with an
// epsilon), with strcmp (String), as CKBOOLs (Boolean) or with memcmp over
// the tester's size.
bool switch_on_parameter_ready(vm::Vm& vm, pg::BehaviorId b) {
    if (!params_live(vm, b))
        return false;
    const pg::Behavior& beh = *vm.module.behavior(b);
    const std::optional<Bytes> tester = input(vm, b, 0);
    if (!tester || !fits(local(vm, b, 0), sizeof(float)))
        return false;
    const pg::Guid type = input_type(vm, b, 0);
    const bool text = type == String;
    if (text && !has_nul(*tester))
        return false;
    if ((vm.types.is_derived_from(type, Float) || type == Bool) && tester->size() < sizeof(float))
        return false;
    for (std::size_t i = 1; i < beh.input_params.size(); ++i) {
        if (!(input_type(vm, b, i) == type) || !source(vm, b, i))
            continue;
        const std::optional<Bytes> v = input(vm, b, i);
        if (!v || (text ? !has_nul(*v) : v->size() < tester->size()))
            return false;
    }
    return true;
}

// Test.cpp Test: pins 1 and 2 are used without a test; the operator is
// copied into an int and indexes a table of six functions; A and B are read
// with strcmp when their type is String, else copied into an int or a float.
bool test_ready(vm::Vm& vm, pg::BehaviorId b) {
    if (!params_live(vm, b) || vm.module.behavior(b)->input_params.size() < 3)
        return false;
    const std::optional<Bytes> op = input(vm, b, 0);
    if (op) {
        std::int32_t v = CKEQUAL;  // what the block starts from
        if (op->size() > sizeof v)
            return false;
        std::memcpy(&v, op->data(), op->size());
        if (v > 6)
            return false;
    }
    for (std::size_t i = 1; i < 3; ++i) {
        const std::optional<Bytes> v = input(vm, b, i);
        if (input_type(vm, b, i) == String ? v && !has_nul(*v) : !fits(v, sizeof(float)))
            return false;
    }
    return true;
}

// Threshold.cpp Threshold: x and m are not initialised before X, MIN and MAX
// are copied into them, as floats; output 0 takes x's address as its source
// of as many bytes as it holds.
bool threshold_ready(vm::Vm& vm, pg::BehaviorId b) {
    for (std::size_t i = 0; i < 3; ++i) {
        const std::optional<Bytes> v = input(vm, b, i);
        if (!v || v->size() != sizeof(float))
            return false;
    }
    return fits(output(vm, b, 0), sizeof(float));
}

constexpr RealBlock RealBlockTable[] = {
    {"Logics/Behaviors/BinarySwitch.cpp", FillBehaviorBinarySwitchDecl, binary_switch_ready},
    {"Logics/Behaviors/Counter.cpp", FillBehaviorCounterDecl, counter_ready},
    {"Logics/Behaviors/Identity.cpp", FillBehaviorIdentityDecl, identity_ready},
    {"Logics/Behaviors/Nop.cpp", FillBehaviorNopDecl, nullptr},
    {"Logics/Behaviors/ParameterSelector.cpp", FillBehaviorParameterSelectorDecl, parameter_selector_ready},
    {"Logics/Behaviors/sequencer.cpp", FillBehaviorSequencerDecl, sequencer_ready},
    {"Logics/Behaviors/StreamingEvent.cpp", FillBehaviorStreamingEventDecl, streaming_event_ready},
    {"Logics/Behaviors/SwitchOnParameter.cpp", FillBehaviorSwitchOnParameterDecl, switch_on_parameter_ready},
    {"Logics/Behaviors/Test.cpp", FillBehaviorTestDecl, test_ready},
    {"Logics/Behaviors/Threshold.cpp", FillBehaviorThresholdDecl, threshold_ready},
};

}  // namespace

std::span<const RealBlock> real_blocks() {
    return RealBlockTable;
}

// CKGlobals.cpp CKGetPrototypeFromGuid: the creation function, then the
// declaration's GUID and compatible class on the prototype, and the prototype
// on the declaration.
std::optional<Declared> declare(const RealBlock& block) {
    Declared d;
    d.block = &block;
    d.declaration.reset(block.fill());
    if (!d.declaration || !d.declaration->GetCreationFunction()) return std::nullopt;
    CKBehaviorPrototype* proto = nullptr;
    if (d.declaration->GetCreationFunction()(&proto) != CK_OK || !proto) return std::nullopt;
    d.prototype.reset(proto);
    proto->SetGuid(d.declaration->GetGuid());
    proto->SetApplyToClassID(d.declaration->GetCompatibleClassId());
    d.declaration->SetProto(proto);
    return d;
}

}  // namespace reck2::ck
