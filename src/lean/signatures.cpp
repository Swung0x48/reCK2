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
// row's PARAMOP input sources) were not read: some read other behaviours'
// state (CKBoolIsActiveScript in the operation library), so the read side of
// "local" is unverified for every row whose call reaches an operation.

#include "reck2/lean/signature.hpp"

#include <algorithm>
#include <array>
#include <cstddef>

namespace reck2::lean {

using namespace program;

namespace {

constexpr std::array<Signature, 7> Table = {{
    // Logics/Behaviors/ArrayGetElement.cpp, ArrayGetElement: GetTarget (reads
    // the target parameter's real source with update, CKBehavior.cpp
    // GetTarget), GetInputParameterValue 0 and 1, the array's GetElement and
    // GetColumnType, GetOutputParameter(0) with GetGUID,
    // GetParameterClassID, SetValue or CopyValue from a parameter the array
    // holds, CKContext::GetObject, CKIsChildClassOf, ActivateInput(0, FALSE),
    // ActivateOutput 0 or 1.
    {"Get Cell", {0x33b99f51, 0x07d95c45}, 0x00010000},
    // Logics/Behaviors/ArraySetElement.cpp, ArraySetElement: GetTarget,
    // GetInputParameterValue 0 and 1, GetInputParameter(2)->GetRealSource,
    // the array's SetElementValueFromParameter, ActivateInput(0, FALSE),
    // ActivateOutput 0 or 1.
    {"Set Cell", {0x30ed1c6d, 0x4a3b7067}, 0x00010000},
    // TT_Toolbox_RT/Behaviors/Timer.cpp, Timer: the TT TimeManager
    // (TimeManager.h: Reset, Pause, Play, Now, Elapse write its own two
    // fields), IsInputActive 0 to 3, ActivateInput(k, FALSE),
    // ActivateOutput(k, TRUE), the context's DeltaTime,
    // SetOutputParameterValue(0).
    {"TT_Timer", {0x6ac67901, 0x7d2a6059}, 0x00010000},
    // Logics/Behaviors/SwitchOnMessage.cpp, SwitchOnMessage: GetOwner,
    // GetInputParameterCount, IsInputActive 0 and 1, ActivateInput 0 or 1
    // (FALSE), the owner's GetLastFrameMessageCount and GetLastFrameMessage,
    // GetMsgType, GetInputParameterValue(i), ActivateOutput(i).
    {"Switch On Message", {0x1bb23f1d, 0x17ff14b9}, 0x00010000},
    // Interface/Behaviors/Text2D.cpp, Text2D: GetTarget, IsInputActive 0 and
    // 1, ActivateInput (FALSE), ActivateOutput, GetLocalParameterValue(0),
    // the 2D entity's AddPostRenderCallBack; with the Multiple option it calls
    // Text2DRenderCallback itself, whose Multiple branch reads its input
    // parameters (GetInputParameterValue, GetInputParameterReadDataPtr,
    // GetInputParameterObject), GetVersion, CKGetObject and draws through the
    // font manager and the render context. The other branch writes output
    // parameters 0 and 1, but only from the render callback, outside Execute.
    {"2D Text", {0x055b29fe, 0x662d5ca0}, 0x00020000},
    // Logics/Behaviors/DoOp.cpp, DoOpera: GetInputParameter 0 and 1,
    // GetOutputParameter(0), GetLocalParameterReadDataPtr(0) (the operation
    // function its load callback stored), that operation function on the
    // three parameters, DataChanged of the output, ActivateInput(0, FALSE),
    // ActivateOutput(0). The operation function itself was not read; it may
    // read other behaviours' state (CKBoolIsActiveScript).
    {"Op", {0x2d5d6d01, 0x6a353eb0}, 0x00020000},
    // Logics/Behaviors/Test.cpp, Test: ActivateInput(0, FALSE),
    // GetInputParameterValue(0), GetInputParameter 1 and 2 with GetGUID,
    // GetReadDataPtr and GetValue, the parameter manager's IsDerivedFrom,
    // ActivateOutput 0 or 1.
    {"Test", {0x17d66d26, 0x726b7dec}, 0x00010000},
}};

void add(std::vector<Ref>& out, Ref e) {
    if (std::find(out.begin(), out.end(), e) == out.end())
        out.push_back(e);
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

// The operation part follows CKParameterIn::GetReadDataPtr / GetValue, which
// read the real source with update, and CKParameterOut's GetValue /
// GetReadDataPtr, which with update run Update, the owning operation, only
// for an output flagged CK_PARAMETEROUT_PARAMOP (CKParameterOut.cpp); the
// destination part follows CKParameterOut::DataChanged (Values::data_changed).
Reach reach(const Module& m, const value::Values& values, BehaviorId block) {
    Reach r{block, {}};
    const Behavior* b = m.behavior(block);
    if (!b)
        return r;
    for (const IoId io : b->inputs)
        if (m.io(io))
            add(r.entries, io);
    for (const IoId io : b->outputs)
        if (m.io(io))
            add(r.entries, io);
    std::vector<ParamInId> reads;
    for (const ParamInId in : b->input_params)
        if (m.param_in(in))
            reads.push_back(in);
    if (m.param_in(b->target))
        reads.push_back(b->target);
    for (const ParamInId in : reads)
        add(r.entries, in);
    std::vector<ParamId> writes;
    for (const ParamId p : b->output_params)
        if (m.param(p))
            writes.push_back(p);
    for (const ParamId p : b->local_params)
        if (m.param(p))
            writes.push_back(p);
    for (std::size_t i = 0; i < reads.size(); ++i) {
        const ParamId source = values.real_source(reads[i]);
        const Param* q = m.param(source);
        if (!q || (q->object_flags & object_flags::ParamOutParamOp) == 0)
            continue;
        const Operation* op = m.operation(m.as_operation(q->owner));
        if (!op || std::find(writes.begin(), writes.end(), source) != writes.end())
            continue;
        writes.push_back(source);
        for (const ParamInId next : {op->in1, op->in2})
            if (m.param_in(next))
                reads.push_back(next);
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
