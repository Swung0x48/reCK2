// The signature table and the reach of a local call
// (docs/spec/lean-code.md section 11).
//
// Every row was read at the pinned BuildingBlocks commit (a9eb5d1). Its
// comment names the source file, the function, and the CK calls the function
// makes, so that a reader can check it touches only the block's own part of
// the graph state: no other behaviour's state, no program edit, no script
// activated, reset or executed. What it does to the world (arrays, managers,
// render callbacks, messages it reads) does not count (definition 2).
// Operations a call reaches (Op's bound operation, and those behind any
// row's PARAMOP input sources) count by the operation table below: a call
// reaching one of its operations, an operation that cannot be told or one
// whose edits the root's version does not show is opaque (local_block). The
// other operation functions were not each read.

#include "reck2/lean/signature.hpp"

#include <algorithm>
#include <array>
#include <cstddef>

namespace reck2::lean {

using namespace program;

namespace {

// Op (DoOp.cpp): its load callback binds the operation function from the
// operation GUID in local parameters 1 and 2 (CKM_BEHAVIORLOAD of
// DoOperaCallBack, the "new version" branch), and DoOpera runs it. A block of
// the old shape (two local parameters, an index into DoOp_BackCompatibility)
// cannot be told here.
std::optional<Guid> op_operation(const Module& m, const value::Values& values, BehaviorId block) {
    const Behavior* b = m.behavior(block);
    if (!b || b->local_params.size() < 3)
        return std::nullopt;
    std::uint32_t d[2] = {};
    for (std::size_t k = 0; k < 2; ++k) {
        const auto v = values.store().value(b->local_params[k + 1]);
        if (!v || v->size() != 4)
            return std::nullopt;
        for (std::size_t i = 0; i < 4; ++i)
            d[k] |= static_cast<std::uint32_t>((*v)[i]) << (8 * i);
    }
    return Guid{d[0], d[1]};
}

constexpr std::array<Signature, 7> Table = {{
    // Logics/Behaviors/ArrayGetElement.cpp, ArrayGetElement: GetTarget (reads
    // the target parameter's real source with update, CKBehavior.cpp
    // GetTarget), GetInputParameterValue 0 and 1, the array's GetElement and
    // GetColumnType, GetOutputParameter(0) with GetGUID,
    // GetParameterClassID, SetValue or CopyValue from a parameter the array
    // holds, CKContext::GetObject, CKIsChildClassOf, ActivateInput(0, FALSE),
    // ActivateOutput 0 or 1.
    {"Get Cell", {0x33b99f51, 0x07d95c45}, 0x00010000, nullptr},
    // Logics/Behaviors/ArraySetElement.cpp, ArraySetElement: GetTarget,
    // GetInputParameterValue 0 and 1, GetInputParameter(2)->GetRealSource,
    // the array's SetElementValueFromParameter, ActivateInput(0, FALSE),
    // ActivateOutput 0 or 1.
    {"Set Cell", {0x30ed1c6d, 0x4a3b7067}, 0x00010000, nullptr},
    // TT_Toolbox_RT/Behaviors/Timer.cpp, Timer: the TT TimeManager
    // (TimeManager.h: Reset, Pause, Play, Now, Elapse write its own two
    // fields), IsInputActive 0 to 3, ActivateInput(k, FALSE),
    // ActivateOutput(k, TRUE), the context's DeltaTime,
    // SetOutputParameterValue(0).
    {"TT_Timer", {0x6ac67901, 0x7d2a6059}, 0x00010000, nullptr},
    // Logics/Behaviors/SwitchOnMessage.cpp, SwitchOnMessage: GetOwner,
    // GetInputParameterCount, IsInputActive 0 and 1, ActivateInput 0 or 1
    // (FALSE), the owner's GetLastFrameMessageCount and GetLastFrameMessage,
    // GetMsgType, GetInputParameterValue(i), ActivateOutput(i).
    {"Switch On Message", {0x1bb23f1d, 0x17ff14b9}, 0x00010000, nullptr},
    // Interface/Behaviors/Text2D.cpp, Text2D: GetTarget, IsInputActive 0 and
    // 1, ActivateInput (FALSE), ActivateOutput, GetLocalParameterValue(0),
    // the 2D entity's AddPostRenderCallBack; with the Multiple option it calls
    // Text2DRenderCallback itself, whose Multiple branch reads its input
    // parameters (GetInputParameterValue, GetInputParameterReadDataPtr,
    // GetInputParameterObject), GetVersion, CKGetObject and draws through the
    // font manager and the render context. The other branch writes output
    // parameters 0 and 1, but only from the render callback, outside Execute.
    {"2D Text", {0x055b29fe, 0x662d5ca0}, 0x00020000, nullptr},
    // Logics/Behaviors/DoOp.cpp, DoOpera: GetInputParameter 0 and 1,
    // GetOutputParameter(0), GetLocalParameterReadDataPtr(0) (the operation
    // function its load callback stored), that operation function on the
    // three parameters, DataChanged of the output, ActivateInput(0, FALSE),
    // ActivateOutput(0). The operation function goes by the operation table.
    {"Op", {0x2d5d6d01, 0x6a353eb0}, 0x00020000, op_operation},
    // Logics/Behaviors/Test.cpp, Test: ActivateInput(0, FALSE),
    // GetInputParameterValue(0), GetInputParameter 1 and 2 with GetGUID,
    // GetReadDataPtr and GetValue, the parameter manager's IsDerivedFrom,
    // ActivateOutput 0 or 1.
    {"Test", {0x17d66d26, 0x726b7dec}, 0x00010000, nullptr},
}};

// The operation table: the operation GUIDs under which the operation library
// (ParameterOperationFunctions.cpp at the pinned commit 85767ad) registers a
// function that reads a behaviour or a script. Keyed by GUID, not by the
// function the types select, so a build without the library's functions
// (every operation bound to none) decides the same; that takes in the
// BeObject variant of Is Active (IsActiveInCurrentScene) too.
struct ScriptStateOperation {
    const char* name;
    Guid guid;
};
constexpr std::array<ScriptStateOperation, 3> ScriptStateOperations = {{
    // CKBoolIsActiveScript: CKBehavior::IsActive of the script its input names.
    {"Is Active", {0x2f6e7455, 0x5fb82ac8}},
    // CKScriptGetScriptBeObjectInt / ...String: CKBeObject::GetScript, and the
    // script's name for the second.
    {"Get Script", {0x250020d4, 0x10d51b91}},
    // CKIntGetScriptCountBeObject: CKBeObject::GetScriptCount.
    {"Get Script Count", {0x551c20ba, 0x20da6d50}},
}};

void add(std::vector<Ref>& out, Ref e) {
    if (std::find(out.begin(), out.end(), e) == out.end())
        out.push_back(e);
}

// Whether an edit that changes which operations `r` reaches raises the
// version of the block's root, which the unit's answer rests on: every input
// parameter on the way and every operation is owned under that root (the
// owners edit.cpp's owner_behavior touches).
bool under_root(const Module& m, const Reach& r) {
    const BehaviorId root = m.root_of(r.block);
    const auto operation = [&](OperationId op) { return m.root_of(m.operation(op)->owner) == root; };
    return std::all_of(r.operations.begin(), r.operations.end(), operation) &&
           std::all_of(r.inputs.begin(), r.inputs.end(), [&](ParamInId in) {
               const Ref owner = m.param_in(in)->owner;
               const OperationId op = m.as_operation(owner);
               return m.operation(op) ? operation(op) : m.root_of(m.as_behavior(owner)) == root;
           });
}

}  // namespace

std::span<const Signature> signatures() {
    return Table;
}

// CK binds a block's function by GUID (CKBehavior.cpp InitFctPtrFromGuid):
// the prototype's own function is the one an import of the block's GUID
// names, whatever version that import has.
const Signature* signature_of(const Module& m, BehaviorId block) {
    const Behavior* b = m.behavior(block);
    if (!b)
        return nullptr;
    const Prototype* reported = m.prototype(b->prototype);
    const Prototype* function = b->function.host == 0 ? m.prototype(b->function.prototype) : nullptr;
    if (!reported || !function || !(function->guid == reported->guid))
        return nullptr;
    for (const Signature& s : Table)
        if (s.guid == reported->guid && s.version == reported->version)
            return &s;
    return nullptr;
}

bool reads_script_state(Guid operation) {
    return std::any_of(ScriptStateOperations.begin(), ScriptStateOperations.end(),
                       [operation](const ScriptStateOperation& o) { return o.guid == operation; });
}

std::vector<std::optional<Guid>> operations_reached(const Module& m, const value::Values& values, BehaviorId block) {
    std::vector<std::optional<Guid>> out;
    if (const Signature* row = signature_of(m, block); row && row->operation)
        out.push_back(row->operation(m, values, block));
    for (const OperationId op : reach(m, values, block).operations)
        out.push_back(m.operation(op)->operation);
    return out;
}

bool local_block(const Module& m, const value::Values& values, BehaviorId block) {
    if (!signature_of(m, block) || !under_root(m, reach(m, values, block)))
        return false;
    const std::vector<std::optional<Guid>> ops = operations_reached(m, values, block);
    return std::none_of(ops.begin(), ops.end(), [](const std::optional<Guid>& g) { return !g || reads_script_state(*g); });
}

// The operation part follows CKParameterIn::GetReadDataPtr / GetValue, which
// read the real source with update, and CKParameterOut's GetValue /
// GetReadDataPtr, which with update run Update, the owning operation, only
// for an output flagged CK_PARAMETEROUT_PARAMOP (CKParameterOut.cpp); the
// destination part follows CKParameterOut::DataChanged (Values::data_changed).
Reach reach(const Module& m, const value::Values& values, BehaviorId block) {
    Reach r{block, {}, {}, {}};
    const Behavior* b = m.behavior(block);
    if (!b)
        return r;
    for (const IoId io : b->inputs)
        if (m.io(io))
            add(r.entries, io);
    for (const IoId io : b->outputs)
        if (m.io(io))
            add(r.entries, io);
    const auto read = [&](ParamInId in) {
        if (m.param_in(in) && std::find(r.inputs.begin(), r.inputs.end(), in) == r.inputs.end())
            r.inputs.push_back(in);
    };
    for (const ParamInId in : b->input_params)
        read(in);
    read(b->target);
    for (const ParamInId in : r.inputs)
        add(r.entries, in);
    std::vector<ParamId> writes;
    for (const ParamId p : b->output_params)
        if (m.param(p))
            writes.push_back(p);
    for (const ParamId p : b->local_params)
        if (m.param(p))
            writes.push_back(p);
    for (std::size_t i = 0; i < r.inputs.size(); ++i) {
        if (const ParamIn* in = m.param_in(r.inputs[i]); in->is_shared())
            read(m.as_param_in(in->source));
        const ParamId source = values.real_source(r.inputs[i]);
        const Param* q = m.param(source);
        if (!q || (q->object_flags & object_flags::ParamOutParamOp) == 0)
            continue;
        const Operation* op = m.operation(m.as_operation(q->owner));
        if (!op || std::find(writes.begin(), writes.end(), source) != writes.end())
            continue;
        writes.push_back(source);
        r.operations.push_back(m.as_operation(q->owner));
        read(op->in1);
        read(op->in2);
    }
    for (std::size_t i = 0; i < writes.size(); ++i)
        for (const ParamId d : m.param(writes[i])->destinations)
            if (m.param(d) && std::find(writes.begin(), writes.end(), d) == writes.end())
                writes.push_back(d);
    for (const ParamId p : writes)
        add(r.entries, p);
    return r;
}

bool may_change(const Reach& r, const state::ItemRef& item, std::uint32_t changed) {
    using state::ItemKind;
    if (item.kind == ItemKind::BehaviorFlags)
        return item.entry == Ref(r.block) && (changed & ~OwnFlagBits) == 0;
    if (item.kind == ItemKind::GraphBookkeeping)
        return false;
    return std::find(r.entries.begin(), r.entries.end(), item.entry) != r.entries.end();
}

}  // namespace reck2::lean
