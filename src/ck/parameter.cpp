// The parameter handles (n1-handles.md H5): CKParameterIn, CKParameter,
// CKParameterOut and CKParameterLocal. Construction follows the reference's
// constructors; the value functions go from the handle to its entry
// (m_Context, m_ID) and do there what value::Values does for the same CK
// member, on the VM's store, so a value never lives in the handle
// (CKParameter.cpp, CKParameterOut.cpp, CKParameterLocal.cpp; Values follows
// them step by step and names each). The virtual functions no block of this
// round calls are in fatal_stubs.cpp.

#include <cstring>

#include "CKAll.h"
#include "reck2/ck/context.hpp"

CK_CLASSID CKParameterIn::m_ClassID = CKCID_PARAMETERIN;
CK_CLASSID CKParameter::m_ClassID = CKCID_PARAMETER;
CK_CLASSID CKParameterOut::m_ClassID = CKCID_PARAMETEROUT;
CK_CLASSID CKParameterLocal::m_ClassID = CKCID_PARAMETERLOCAL;

namespace {

namespace pg = reck2::program;

reck2::vm::Vm& vm_of(CKObject& handle) {
    return reck2::ck::context_of(*handle.GetCKContext()).vm();
}

// The parameter entry a handle stands for; empty for a handle without one.
pg::ParamId param_of(CKObject& handle) {
    const auto entry = reck2::ck::context_of(*handle.GetCKContext()).entry_of(handle);
    return entry ? vm_of(handle).module.as_param(*entry) : pg::ParamId{};
}

reck2::value::Values& values_of(CKObject& handle) {
    return vm_of(handle).interp.values();
}

CKERROR error(reck2::value::Result r) {
    return static_cast<CKERROR>(r);
}

// CKParameter::GetValue, after CKParameterOut::GetValue's Update (Values::read
// updates only an operation output, and only when asked): a NULL buf, then
// no value, then the whole value into buf, whose size CK takes on trust.
CKERROR get_value(CKParameter& p, void* buf, CKBOOL update) {
    const auto value = values_of(p).read(param_of(p), update != FALSE);
    if (!buf)
        return CKERR_INVALIDPARAMETER;
    if (value.empty())
        return CKERR_NOTINITIALIZED;
    std::memcpy(buf, value.data(), value.size());
    return CK_OK;
}

CKERROR set_value(CKParameter& p, const void* buf, int size) {
    return error(values_of(p).set_value(param_of(p), static_cast<const std::uint8_t*>(buf), size));
}

CKERROR copy_value(CKParameter& p, CKParameter* source, CKBOOL update) {
    if (!source)
        return CKERR_INVALIDPARAMETER;
    const pg::ParamId from = param_of(*source);
    if (!from)
        return CKERR_INVALIDPARAMETER;
    return error(values_of(p).copy_value(param_of(p), from, update != FALSE));
}

void* read_ptr(CKParameter& p, CKBOOL update) {
    const auto value = values_of(p).read(param_of(p), update != FALSE);
    return value.empty() ? nullptr : const_cast<std::uint8_t*>(value.data());
}

}  // namespace

// ---- CKParameterIn: the inline readers are the header's; m_Owner, the source
// and m_ParamType follow the field rule (Context::sync).

CKParameterIn::CKParameterIn(CKContext* Context, CKSTRING name, int type)
    : CKObject(Context, name),
      m_Owner(nullptr),
      m_OutSource(nullptr),
      m_ParamType(Context->GetParameterManager()->GetParameterTypeDescription(type)) {}

CKParameterIn::~CKParameterIn() = default;

CK_CLASSID CKParameterIn::GetClassID() {
    return m_ClassID;
}

// CKParameterIn.cpp SetType and SetGUID (the GUID through
// ParameterGuidToType, -1 for an unknown one, whose type record is NULL).
// The walk with UpdateSource and the source local's value are
// state::set_param_in_type's; the context syncs the handles before the
// block reads m_ParamType again.
void CKParameterIn::SetType(CKParameterType type, CKBOOL UpdateSource, CKSTRING NewName) {
    reck2::ck::Context& context = reck2::ck::context_of(*m_Context);
    const auto entry = context.entry_of(*this);
    if (entry)
        context.set_param_in_type(context.vm().module.as_param_in(*entry), type, UpdateSource != FALSE, NewName);
}

void CKParameterIn::SetGUID(CKGUID guid, CKBOOL UpdateSource, CKSTRING NewName) {
    SetType(m_Context->GetParameterManager()->ParameterGuidToType(guid), UpdateSource, NewName);
}

// ---- CKParameter. The reference's constructor also allocates the type's
// default size; here the value is the store's.

CKParameter::CKParameter(CKContext* Context, CKSTRING name, int type)
    : CKObject(Context, name),
      m_Owner(nullptr),
      m_ParamType(Context->GetParameterManager()->GetParameterTypeDescription(type)),
      m_Size(0),
      m_Buffer(nullptr) {}

CKParameter::~CKParameter() = default;

CK_CLASSID CKParameter::GetClassID() {
    return m_ClassID;
}

// CKParameter.cpp GetGUID: m_ParamType's, which the field rule keeps.
CKGUID CKParameter::GetGUID() {
    return m_ParamType ? m_ParamType->Guid : CKGUID();
}

// CKParameter.cpp GetParameterClassID: the class of m_ParamType (an object
// type's), 0 without a type.
CK_CLASSID CKParameter::GetParameterClassID() {
    return m_ParamType ? static_cast<CK_CLASSID>(m_ParamType->Cid) : 0;
}

// CKParameter.cpp SetType and SetGUID (the GUID through ParameterGuidToType):
// Context::set_param_type, whose value rule is state::set_param_type's.
void CKParameter::SetType(CKParameterType type) {
    reck2::ck::Context& context = reck2::ck::context_of(*m_Context);
    if (context.entry_of(*this))
        context.set_param_type(param_of(*this), type);
}

void CKParameter::SetGUID(CKGUID guid) {
    SetType(m_Context->GetParameterManager()->ParameterGuidToType(guid));
}

CKERROR CKParameter::GetValue(void* buf, CKBOOL update) {
    return get_value(*this, buf, update);
}

CKERROR CKParameter::SetValue(const void* buf, int size) {
    return set_value(*this, buf, size);
}

CKERROR CKParameter::CopyValue(CKParameter* param, CKBOOL UpdateParam) {
    return copy_value(*this, param, UpdateParam);
}

void* CKParameter::GetReadDataPtr(CKBOOL update) {
    return read_ptr(*this, update);
}

// CKParameter.cpp SetStringValue: the type's string function reads the text
// (a copy, which it may change) and writes the value through the virtual
// SetValue; CKERR_INVALIDOPERATION without one (types.cpp gives few).
CKERROR CKParameter::SetStringValue(CKSTRING Value) {
    if (!m_ParamType || !m_ParamType->Valid || !m_ParamType->StringFunction)
        return CKERR_INVALIDOPERATION;
    if (!Value)
        return m_ParamType->StringFunction(this, nullptr, TRUE);
    char* text = CKStrdup(Value);
    const CKERROR result = m_ParamType->StringFunction(this, text, TRUE);
    CKDeletePointer(text);
    return result;
}

// CKParameter.cpp GetValueObject: NULL without a value or for one shorter
// than a CK_ID, else its first four bytes through GetObject.
CKObject* CKParameter::GetValueObject(CKBOOL update) {
    const void* data = GetReadDataPtr(update);
    if (!data || GetDataSize() < static_cast<int>(sizeof(CK_ID)))
        return nullptr;
    CK_ID id = 0;
    std::memcpy(&id, data, sizeof(CK_ID));
    return m_Context->GetObject(id);
}

void* CKParameter::GetWriteDataPtr() {
    const auto bytes = values_of(*this).write_ptr(param_of(*this));
    return bytes.empty() ? nullptr : bytes.data();
}

int CKParameter::GetDataSize() {
    const auto value = vm_of(*this).store.value(param_of(*this));
    return value ? static_cast<int>(value->size()) : 0;
}

// ---- CKParameterOut

CKParameterOut::CKParameterOut(CKContext* Context, CKSTRING name) : CKParameter(Context, name) {}

CKParameterOut::~CKParameterOut() = default;

CK_CLASSID CKParameterOut::GetClassID() {
    return m_ClassID;
}

CKERROR CKParameterOut::GetValue(void* buf, CKBOOL update) {
    return get_value(*this, buf, update);
}

CKERROR CKParameterOut::SetValue(const void* buf, int size) {
    return set_value(*this, buf, size);
}

CKERROR CKParameterOut::CopyValue(CKParameter* param, CKBOOL UpdateParam) {
    return copy_value(*this, param, UpdateParam);
}

void* CKParameterOut::GetReadDataPtr(CKBOOL update) {
    return read_ptr(*this, update);
}

void CKParameterOut::DataChanged() {
    values_of(*this).data_changed(param_of(*this));
}

// ---- CKParameterLocal

CKParameterLocal::CKParameterLocal(CKContext* Context, CKSTRING name, int type) : CKParameter(Context, name, type) {}

CKParameterLocal::~CKParameterLocal() = default;

CK_CLASSID CKParameterLocal::GetClassID() {
    return m_ClassID;
}

CKERROR CKParameterLocal::SetValue(const void* buf, int size) {
    return set_value(*this, buf, size);
}

CKERROR CKParameterLocal::CopyValue(CKParameter* param, CKBOOL UpdateParam) {
    return copy_value(*this, param, UpdateParam);
}

// CKParameterLocal.cpp SetStringValue: refused for a "myself" local.
CKERROR CKParameterLocal::SetStringValue(CKSTRING Value) {
    if (m_ObjectFlags & CK_PARAMETERIN_THIS)
        return CKERR_INVALIDPARAMETER;
    return CKParameter::SetStringValue(Value);
}

void* CKParameterLocal::GetWriteDataPtr() {
    return CKParameter::GetWriteDataPtr();  // Values::write_ptr refuses a "myself" local
}
