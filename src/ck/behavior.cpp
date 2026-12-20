// CKBehavior members a building block calls on itself (n1-handles.md H4): each
// goes from the handle to its entry (m_Context, m_ID) and does there what the
// interpreter's BlockContext does for the same CK member, on the VM's store.

#include <cstring>

#include "CKAll.h"
#include "reck2/ck/context.hpp"

namespace {

using reck2::program::BehaviorId;

// The block a handle stands for. A handle without an entry gives an empty
// block, on which every position is out of range: CK's GetInput and the like
// give NULL there.
reck2::interp::BlockContext block_of(CKBehavior& beh) {
    reck2::ck::Context& context = reck2::ck::context_of(*beh.GetCKContext());
    const auto entry = context.entry_of(beh);
    reck2::vm::Vm& vm = context.vm();
    return {vm.interp, entry ? vm.module.as_behavior(*entry) : BehaviorId{}};
}

}  // namespace

// CKBehavior.cpp ActivateInput / ActivateOutput: a negative or missing
// position does nothing, else CKBehaviorIO::Activate (any non-zero value
// activates).
void CKBehavior::ActivateInput(int pos, CKBOOL active) {
    block_of(*this).activate_input(pos, active != FALSE);
}

void CKBehavior::ActivateOutput(int pos, CKBOOL active) {
    block_of(*this).activate_output(pos, active != FALSE);
}

// CKBehavior.cpp GetInputParameterValue, CKParameterIn::GetValue and the
// source's CKParameter(Out)::GetValue, in their order: no input parameter at
// pos gives CKERR_INVALIDPARAMETER, no real source CKERR_NOTINITIALIZED; then
// an operation output is evaluated (CKParameterOut::Update), and only after
// that a NULL buf gives CKERR_INVALIDPARAMETER and no value
// CKERR_NOTINITIALIZED; else the value is copied whole into buf, whose size
// CK takes on trust.
CKERROR CKBehavior::GetInputParameterValue(int pos, void* buf) {
    reck2::interp::BlockContext block = block_of(*this);
    reck2::value::Values& values = block.values();
    const reck2::program::ParamInId in = block.input_param(pos);
    if (!block.interpreter().module().param_in(in))
        return CKERR_INVALIDPARAMETER;
    const reck2::program::ParamId source = values.real_source(in);
    if (!source)
        return CKERR_NOTINITIALIZED;
    const auto value = values.read(source);
    if (!buf)
        return CKERR_INVALIDPARAMETER;
    if (value.empty())
        return CKERR_NOTINITIALIZED;
    std::memcpy(buf, value.data(), value.size());
    return CK_OK;
}
