// CKBehavior members a building block calls on itself (n1-handles.md H4 to H7),
// in CKBehavior.cpp's way: positions go to the entry's lists (m_Context,
// m_ID), IO bits to the VM's store through the interpreter's BlockContext,
// parameters to their handles, whose virtual functions read and write the
// store (parameter.cpp).

#include "CKAll.h"
#include "reck2/ck/context.hpp"
#include "reck2/program/edit.hpp"

namespace {

using reck2::program::BehaviorId;

reck2::ck::Context& context_of(CKBehavior& beh) {
    return reck2::ck::context_of(*beh.GetCKContext());
}

// The block a handle stands for. A handle without an entry gives an empty
// block, on which every position is out of range: CK's GetInput and the like
// give NULL there.
reck2::interp::BlockContext block_of(CKBehavior& beh) {
    reck2::ck::Context& context = context_of(beh);
    const auto entry = context.entry_of(beh);
    reck2::vm::Vm& vm = context.vm();
    return {vm.interp, entry ? vm.module.as_behavior(*entry) : BehaviorId{}};
}

const reck2::program::Behavior* entry_of(CKBehavior& beh) {
    reck2::interp::BlockContext block = block_of(beh);
    return block.interpreter().module().behavior(block.block());
}

}  // namespace

// CKBehavior.cpp ActivateInput / ActivateOutput: a negative or missing
// position does nothing, else CKBehaviorIO::Activate (any non-zero value
// activates). IsInputActive: FALSE for a negative or missing position.
void CKBehavior::ActivateInput(int pos, CKBOOL active) {
    block_of(*this).activate_input(pos, active != FALSE);
}

void CKBehavior::ActivateOutput(int pos, CKBOOL active) {
    block_of(*this).activate_output(pos, active != FALSE);
}

CKBOOL CKBehavior::IsInputActive(int pos) {
    return block_of(*this).is_input_active(pos) ? TRUE : FALSE;
}

int CKBehavior::GetInputCount() {
    return block_of(*this).input_count();
}

int CKBehavior::GetOutputCount() {
    return block_of(*this).output_count();
}

int CKBehavior::GetInputParameterCount() {
    const reck2::program::Behavior* b = entry_of(*this);
    return b ? static_cast<int>(b->input_params.size()) : 0;
}

int CKBehavior::GetOutputParameterCount() {
    const reck2::program::Behavior* b = entry_of(*this);
    return b ? static_cast<int>(b->output_params.size()) : 0;
}

int CKBehavior::GetLocalParameterCount() {
    const reck2::program::Behavior* b = entry_of(*this);
    return b ? static_cast<int>(b->local_params.size()) : 0;
}

// GetInputParameter, GetOutputParameter, GetLocalParameter: NULL out of
// range; CK casts the list's object to the class the member names.
CKParameterIn* CKBehavior::GetInputParameter(int pos) {
    return context_of(*this).param_in(block_of(*this).input_param(pos));
}

CKParameterOut* CKBehavior::GetOutputParameter(int pos) {
    return static_cast<CKParameterOut*>(context_of(*this).param(block_of(*this).output_param(pos)));
}

CKParameterLocal* CKBehavior::GetLocalParameter(int pos) {
    return static_cast<CKParameterLocal*>(context_of(*this).param(block_of(*this).local_param(pos)));
}

// CKBehavior.cpp InitFromPrototype: no prototype gives
// CKERR_INVALIDPARAMETER, a behaviour without block data (a graph, or a
// handle without an entry) CKERR_INVALIDOBJECT; the rest is
// Context::init_from_prototype. The prototype's callback mask is private to
// the prototype and its friend CKBehavior, so it is read here.
CKERROR CKBehavior::InitFromPrototype(CKBehaviorPrototype* proto) {
    if (!proto)
        return CKERR_INVALIDPARAMETER;
    const reck2::program::Behavior* b = entry_of(*this);
    if (!b || b->kind != reck2::program::BehaviorKind::Function)
        return CKERR_INVALIDOBJECT;
    return context_of(*this).init_from_prototype(block_of(*this).block(), *proto,
                                                 {proto->m_CallBackMask, proto->m_CallBackParam});
}

// CKBehavior.cpp InitFctPtrFromGuid: an invalid GUID, or one without a
// prototype (CKGetPrototypeFromGuid: the context's compiled prototypes), is
// CKERR_INVALIDGUID; else the block takes the GUID and InitFctPtrFromPrototype
// runs, where a behaviour without block data is CKERR_INVALIDOBJECT; the rest
// is Context::init_fct_ptr.
CKERROR CKBehavior::InitFctPtrFromGuid(CKGUID Guid) {
    if (!Guid.IsValid())
        return CKERR_INVALIDGUID;
    const reck2::ck::Declared* d = context_of(*this).prototype(Guid);
    if (!d)
        return CKERR_INVALIDGUID;
    const reck2::program::Behavior* b = entry_of(*this);
    if (!b || b->kind != reck2::program::BehaviorKind::Function)
        return CKERR_INVALIDOBJECT;
    CKBehaviorPrototype& proto = *d->prototype;
    return context_of(*this).init_fct_ptr(block_of(*this).block(), proto,
                                          {proto.m_CallBackMask, proto.m_CallBackParam});
}

// CKBehavior.cpp SetFunction, GetFunction, GetVersion: only a block with
// block data (a function block) has them; GetVersion is m_Version, here the
// version of the block's prototype import (0 for none).
void CKBehavior::SetFunction(CKBEHAVIORFCT fct) {
    reck2::ck::Context& context = context_of(*this);
    const reck2::program::BehaviorId block = block_of(*this).block();
    reck2::program::set_function(context.vm().module, block, context.kernel_for(block, fct));
}

CKBEHAVIORFCT CKBehavior::GetFunction() {
    const reck2::program::Behavior* b = entry_of(*this);
    if (!b || b->kind != reck2::program::BehaviorKind::Function)
        return nullptr;
    return context_of(*this).function_of(b->function);
}

CKDWORD CKBehavior::GetVersion() {
    const reck2::program::Behavior* b = entry_of(*this);
    if (!b || b->kind != reck2::program::BehaviorKind::Function)
        return 0;
    const reck2::program::Prototype* p = context_of(*this).vm().module.prototype(b->prototype);
    return p ? p->version : 0;
}

// CKBehavior.cpp GetOwner: the object of m_Owner, here the world object of
// the entry's owner CK_ID (Context::world_object; the program keeps the
// owner, the field rule does not write m_Owner).
CKBeObject* CKBehavior::GetOwner() {
    const reck2::program::Behavior* b = entry_of(*this);
    return b ? context_of(*this).world_object(b->owner_object) : nullptr;
}

int CKBehavior::CallCallbackFunction(CKDWORD Message) {
    return context_of(*this).call_callback(block_of(*this).block(), Message);
}

// CKBehavior.cpp GetInputParameterValue: no input parameter gives
// CKERR_INVALIDPARAMETER, no real source CKERR_NOTINITIALIZED (the inline
// CKParameterIn::GetRealSource walks the handles' pointers), else the
// source's GetValue.
CKERROR CKBehavior::GetInputParameterValue(int pos, void* buf) {
    CKParameterIn* in = GetInputParameter(pos);
    if (!in)
        return CKERR_INVALIDPARAMETER;
    CKParameter* source = in->GetRealSource();
    if (!source)
        return CKERR_NOTINITIALIZED;
    return source->GetValue(buf);
}

// GetInputParameterReadDataPtr, GetLocalParameterReadDataPtr: NULL without
// the parameter, else its GetReadDataPtr (the input's inline one reads its
// real source's).
void* CKBehavior::GetInputParameterReadDataPtr(int pos) {
    CKParameterIn* in = GetInputParameter(pos);
    return in ? in->GetReadDataPtr() : nullptr;
}

void* CKBehavior::GetLocalParameterReadDataPtr(int pos) {
    CKParameterLocal* p = GetLocalParameter(pos);
    return p ? p->GetReadDataPtr() : nullptr;
}

// GetOutputParameterValue, SetOutputParameterValue, GetLocalParameterValue,
// SetLocalParameterValue: CKERR_INVALIDPARAMETER without the parameter, else
// its GetValue or SetValue.
CKERROR CKBehavior::GetOutputParameterValue(int pos, void* buf) {
    CKParameterOut* p = GetOutputParameter(pos);
    return p ? p->GetValue(buf) : CKERR_INVALIDPARAMETER;
}

CKERROR CKBehavior::SetOutputParameterValue(int pos, const void* buf, int size) {
    CKParameterOut* p = GetOutputParameter(pos);
    return p ? p->SetValue(buf, size) : CKERR_INVALIDPARAMETER;
}

CKERROR CKBehavior::GetLocalParameterValue(int pos, void* buf) {
    CKParameterLocal* p = GetLocalParameter(pos);
    return p ? p->GetValue(buf) : CKERR_INVALIDPARAMETER;
}

CKERROR CKBehavior::SetLocalParameterValue(int pos, const void* buf, int size) {
    CKParameterLocal* p = GetLocalParameter(pos);
    return p ? p->SetValue(buf, size) : CKERR_INVALIDPARAMETER;
}
