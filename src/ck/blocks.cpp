#include "reck2/ck/blocks.hpp"

#include <algorithm>
#include <cstdint>
#include <cstring>
#include <optional>
#include <span>
#include <string>
#include <string_view>

// The declaration functions of the compiled sources (src/ck/CMakeLists.txt).
CKObjectDeclaration* FillBehaviorBinarySwitchDecl();
CKObjectDeclaration* FillBehaviorCalculatorDecl();
CKObjectDeclaration* FillBehaviorCounterDecl();
CKObjectDeclaration* FillBehaviorIdentityDecl();
CKObjectDeclaration* FillBehaviorInterpolatorDecl();
CKObjectDeclaration* FillBehaviorNopDecl();
CKObjectDeclaration* FillBehaviorParameterSelectorDecl();
CKObjectDeclaration* FillBehaviorSequencerDecl();
CKObjectDeclaration* FillBehaviorStreamingEventDecl();
CKObjectDeclaration* FillBehaviorSwitchOnParameterDecl();
CKObjectDeclaration* FillBehaviorTestDecl();
CKObjectDeclaration* FillBehaviorThresholdDecl();

// Functions the callbacks swap in (Counter.cpp CounterCallBack,
// Interpolator.cpp InterpolatorCallBack).
int Counter(const CKBehaviorContext& behcontext);
int CounterV2(const CKBehaviorContext& behcontext);
int ColorHSVInterpolator(const CKBehaviorContext& behcontext);
int InterpolatorColor(const CKBehaviorContext& behcontext);
int InterpolatorFloat(const CKBehaviorContext& behcontext);
int InterpolatorInt(const CKBehaviorContext& behcontext);
int InterpolatorMatrix(const CKBehaviorContext& behcontext);
int InterpolatorVector(const CKBehaviorContext& behcontext);
int Interpolator2DVector(const CKBehaviorContext& behcontext);
int InterpolatorQuaternion(const CKBehaviorContext& behcontext);
int InterpolatorRectangle(const CKBehaviorContext& behcontext);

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

pg::Guid guid_of(CKGUID g) {
    return {g.d1, g.d2};
}

const pg::Guid Float = guid_of(CKPGUID_FLOAT);
const pg::Guid Bool = guid_of(CKPGUID_BOOL);
const pg::Guid String = guid_of(CKPGUID_STRING);

// BinarySwitch.cpp BinarySwitch: Condition is copied into a CKBOOL.
bool binary_switch_ready(vm::Vm& vm, pg::BehaviorId b) {
    return fits(input(vm, b, 0), sizeof(CKBOOL));
}

// Calculator.cpp Calculator (with CreateNodeStack and EvalNode): the
// expression (input 0) and local 0 are compared with strcmp and the
// expression is copied with CKStrdup; local 1 is read as a Node_Total_Struct;
// the result goes out of a float[3] by SetOutputParameterValue, which copies
// output 0's own size. The expression is upper-cased (CKStrupr, ASCII only)
// and stripped of white space (remove_space: isspace, whose set in the C
// locale is the one below), then parsed into global arrays of 256 entries
// (Calculator.h node_stack, op_stack, token): a character pushes at most two
// nodes (a leading minus pushes a zero node in GetExpression and an operator
// node when the stacks drain) and at most one operator, so 128 characters
// keep every array inside its bounds. A one-letter token names input
// parameter letter - 'A' + 1, whose absence leaves a node's type
// uninitialised; every input after the expression is read by GetValue into a
// float[3], which keeps what it held when there is no source. A letter is
// taken for such a token when nothing but an operator, a parenthesis, a
// leading .X, .Y or .Z (state 0 keeps expecting an operand after it) or the
// end stands on either side of it (the operator tags of op_signification;
// GetExpression): every real one is. The block takes a letter before SIN(
// and the like too, the rule does not; that parse stops with CREATION_ERROR.
// Not covered (no rule can see them without parsing or evaluating): after a
// run-time error (division by zero, SQRT of a negative, LN of 0, .X of a
// float) EvalNode leaves the float[3] uninitialised, and a float result into
// a Vector output leaves its last two floats so; either goes into the output.
// CreateNodeStack does not test its end state, so an expression missing an
// operand ("A+", "-", "SIN(") parses and EvalNode reads below the node array;
// and after a good parse and then a failed one nb_node keeps its count while
// node_stack is NULL, so an expression that is literally "#####" evaluates
// from a null array (n1-handles.md KnownExceptions).
bool calculator_ready(vm::Vm& vm, pg::BehaviorId b) {
    struct NodeTotal {  // Calculator.h Node_Total_Struct
        int nb_node;
        void* node_stack;
    };
    const pg::Behavior& beh = *vm.module.behavior(b);
    const std::optional<Bytes> expression = input(vm, b, 0);
    const std::optional<Bytes> cached = local(vm, b, 0);
    const std::optional<Bytes> nodes = local(vm, b, 1);
    if (!params_live(vm, b) || !expression || !has_nul(*expression) || !cached || !has_nul(*cached) || !nodes ||
        nodes->size() != sizeof(NodeTotal) || beh.output_params.empty() || !fits(output(vm, b, 0), 3 * sizeof(float)))
        return false;
    for (std::size_t i = 1; i < beh.input_params.size(); ++i) {
        const std::optional<Bytes> v = input(vm, b, i);
        if (!v || v->size() > 3 * sizeof(float))
            return false;
    }
    std::string text;
    for (const std::uint8_t c : *expression) {
        if (c == 0)
            break;
        if (std::string_view(" \t\n\v\f\r").find(static_cast<char>(c)) == std::string_view::npos)
            text.push_back(static_cast<char>(c >= 'a' && c <= 'z' ? c - ('a' - 'A') : c));
    }
    if (text.size() > 128)
        return false;
    const auto op_before = [](char c) { return std::string_view("+-*/()^\\").find(c) != std::string_view::npos; };
    const auto op_after = [](char c) { return std::string_view("+-*/()^\\.").find(c) != std::string_view::npos; };
    for (std::size_t i = 0; i < text.size(); ++i) {
        if (text[i] < 'A' || text[i] > 'Z')
            continue;
        const bool after_component =
            i >= 2 && text[i - 2] == '.' && std::string_view("XYZ").find(text[i - 1]) != std::string_view::npos;
        if ((i == 0 || op_before(text[i - 1]) || after_component) && (i + 1 == text.size() || op_after(text[i + 1])) &&
            static_cast<std::size_t>(text[i] - 'A' + 1) >= beh.input_params.size())
            return false;
    }
    return true;
}

// Counter.cpp CounterV2 and Counter: the three inputs are copied into ints;
// output 0 is written through its GetWriteDataPtr without a test as an int
// (CounterV2), or read into an int with GetOutputParameterValue (Counter).
bool counter_ready(vm::Vm& vm, pg::BehaviorId b) {
    const std::optional<Bytes> out = output(vm, b, 0);
    return params_live(vm, b) && fits(input(vm, b, 0), sizeof(int)) && fits(input(vm, b, 1), sizeof(int)) &&
           fits(input(vm, b, 2), sizeof(int)) && out && out->size() == sizeof(int);
}

// Identity.cpp Identity: throws unless it has as many output as input
// parameters (CK on MSVC would swallow the exception; here it is not run).
bool identity_ready(vm::Vm& vm, pg::BehaviorId b) {
    const pg::Behavior& beh = *vm.module.behavior(b);
    return params_live(vm, b) && beh.input_params.size() == beh.output_params.size();
}

// Interpolator.cpp, every function its callback gives: Value is copied into
// a float; inputs 0 and 1 are used without a test.
bool interpolator_ready(vm::Vm& vm, pg::BehaviorId b) {
    const pg::Behavior& beh = *vm.module.behavior(b);
    if (!params_live(vm, b) || beh.input_params.size() < 3 || beh.output_params.empty())
        return false;
    const std::optional<Bytes> value = input(vm, b, 2);
    return value && value->size() == sizeof(float);
}

// One function of Interpolator.cpp: A and B are copied into variables of
// `Size` bytes, not every one of them initialised, and the result goes out
// of one by SetOutputParameterValue, which copies output 0's own size. The
// function is the one the block has, which its callback chose from C's type
// at load (InterpolatorCallBack: LOAD, EDITED, SETTINGSEDITED), not C's type
// now.
template <std::size_t Size>
bool interpolates(vm::Vm& vm, pg::BehaviorId b) {
    for (std::size_t i = 0; i < 2; ++i) {
        const std::optional<Bytes> v = input(vm, b, i);
        if (!v || v->size() != Size)
            return false;
    }
    return fits(output(vm, b, 0), Size);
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

constexpr NamedFunction CounterFunctions[] = {
    {"CounterV2", CounterV2},
    {"Counter", Counter},
};

constexpr NamedFunction InterpolatorFunctions[] = {
    {"InterpolatorFloat", InterpolatorFloat, interpolates<sizeof(float)>},
    {"InterpolatorVector", InterpolatorVector, interpolates<sizeof(VxVector)>},
    {"Interpolator2DVector", Interpolator2DVector, interpolates<sizeof(Vx2DVector)>},
    {"InterpolatorInt", InterpolatorInt, interpolates<sizeof(int)>},
    {"InterpolatorColor", InterpolatorColor, interpolates<sizeof(VxColor)>},
    {"ColorHSVInterpolator", ColorHSVInterpolator, interpolates<sizeof(VxColor)>},
    {"InterpolatorMatrix", InterpolatorMatrix, interpolates<sizeof(VxMatrix)>},
    {"InterpolatorQuaternion", InterpolatorQuaternion, interpolates<sizeof(VxQuaternion)>},
    {"InterpolatorRectangle", InterpolatorRectangle, interpolates<sizeof(VxRect)>},
};

constexpr RealBlock RealBlockTable[] = {
    {"Logics/Behaviors/BinarySwitch.cpp", FillBehaviorBinarySwitchDecl, binary_switch_ready, {}, false},
    {"Logics/Behaviors/Calculator.cpp", FillBehaviorCalculatorDecl, calculator_ready, {}, true},
    {"Logics/Behaviors/Counter.cpp", FillBehaviorCounterDecl, counter_ready, CounterFunctions, false},
    {"Logics/Behaviors/Identity.cpp", FillBehaviorIdentityDecl, identity_ready, {}, false},
    {"Logics/Behaviors/Interpolator.cpp", FillBehaviorInterpolatorDecl, interpolator_ready, InterpolatorFunctions, false},
    {"Logics/Behaviors/Nop.cpp", FillBehaviorNopDecl, nullptr, {}, false},
    {"Logics/Behaviors/ParameterSelector.cpp", FillBehaviorParameterSelectorDecl, parameter_selector_ready, {}, false},
    {"Logics/Behaviors/sequencer.cpp", FillBehaviorSequencerDecl, sequencer_ready, {}, false},
    {"Logics/Behaviors/StreamingEvent.cpp", FillBehaviorStreamingEventDecl, streaming_event_ready, {}, false},
    {"Logics/Behaviors/SwitchOnParameter.cpp", FillBehaviorSwitchOnParameterDecl, switch_on_parameter_ready, {}, false},
    {"Logics/Behaviors/Test.cpp", FillBehaviorTestDecl, test_ready, {}, false},
    {"Logics/Behaviors/Threshold.cpp", FillBehaviorThresholdDecl, threshold_ready, {}, false},
};

}  // namespace

std::span<const RealBlock> real_blocks() {
    return RealBlockTable;
}

const NamedFunction* named_function(const RealBlock& block, CKBEHAVIORFCT function) {
    for (const NamedFunction& f : block.functions)
        if (f.function == function)
            return &f;
    return nullptr;
}

bool runs(const RealBlock& block, CKBehaviorPrototype& proto, CKBEHAVIORFCT function) {
    if (!function)
        return false;
    return block.functions.empty() ? function == proto.GetFunction() : named_function(block, function) != nullptr;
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
