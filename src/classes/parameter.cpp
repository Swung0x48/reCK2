// CKParameter, CKParameterOut and CKParameterLocal.

#include <cstring>

#include "access.hpp"

namespace pg = reck2::program;
namespace of = reck2::program::object_flags;
using reck2::own::Access;
using reck2::own::guid;
using reck2::own::object;

CK_CLASSID CKParameter::m_ClassID = CKCID_PARAMETER;
CK_CLASSID CKParameterOut::m_ClassID = CKCID_PARAMETEROUT;
CK_CLASSID CKParameterLocal::m_ClassID = CKCID_PARAMETERLOCAL;

namespace {

// The bits of a parameter's flag word that are the program's.
constexpr CKDWORD ProgramFlags = of::ParamOutSettings | of::ParamOutParamOp | of::ParamThis;

}  // namespace

// ---- CKParameter

CKParameter::CKParameter(CKContext* Context, CKSTRING name, int type)
    : CKObject(Context, name), engine_(&Access::engine(Context)) {
    CKParameterManager* const types = Context->GetParameterManager();
    pg::Module& m = engine_->scripts.module;
    id_ = m.as_param(engine_->take(pg::Kind::Param));
    if (id_) {
        type_ = types->GetParameterTypeDescription(guid(m.param(id_)->type));
    } else {
        type_ = types->GetParameterTypeDescription(type);
        id_ = m.new_param(pg::ParamClass::Local, type_ ? guid(type_->Guid) : pg::Guid{}, reck2::own::view(name));
    }
    node_ = m.param(id_);
    const bool fresh = engine_->hold(id_, *this);
    if (fresh && type_)
        Access::start_value(*this);
    else if (type_)
        Access::settle(*this);
}

CKParameter::~CKParameter() {
    if (type_ && type_->Valid && type_->DeleteFunction)
        type_->DeleteFunction(this);
    engine_->release(id_, *this);
}

CK_CLASSID CKParameter::GetClassID() {
    return m_ClassID;
}

void Access::settle(CKParameter& p) {
    p.engine_->scripts.nodes.settle(p.id_, reck2::own::value_kind(*p.type_));
}

// The value a type starts with.
void Access::start_value(CKParameter& p) {
    Nodes& nodes = p.engine_->scripts.nodes;
    nodes.resize(p.id_, 0);
    Access::settle(p);
    nodes.resize(p.id_, p.type_->DefaultSize);
    if (p.type_->CreateDefaultFunction)
        p.type_->CreateDefaultFunction(&p);
}

CKObject* CKParameter::GetValueObject(CKBOOL update) {
    const void* const data = Access::read(*this, update != FALSE);
    if (!data || value_->size < static_cast<int>(sizeof(CK_ID)))
        return nullptr;
    CK_ID id;
    std::memcpy(&id, data, sizeof id);
    return m_Context->GetObject(id);
}

CKERROR CKParameter::GetValue(void* buf, CKBOOL) {
    if (!buf)
        return CKERR_INVALIDPARAMETER;
    if (value_->size == 0)
        return CKERR_NOTINITIALIZED;
    std::memcpy(buf, Access::current(*this).data(), static_cast<std::size_t>(value_->size));
    return CK_OK;
}

CKERROR CKParameter::SetValue(const void* buf, int size) {
    Access::current(*this);
    if (size > 0)
        engine_->scripts.nodes.resize(id_, size);
    if (value_->size == 0)
        return CKERR_NOTINITIALIZED;
    if (buf)
        value_->write(buf);
    return CK_OK;
}

CKERROR CKParameter::CopyValue(CKParameter* param, CKBOOL UpdateParam) {
    if (!param)
        return CKERR_INVALIDPARAMETER;
    // Two parameters without a type are compatible in CK, which then calls the missing type's copier.
    if (!type_ || !IsCompatibleWith(param))
        return CKERR_INVALIDPARAMETERTYPE;
    if (UpdateParam && (param->node_->object_flags & of::ParamOutParamOp))
        static_cast<CKParameterOut*>(param)->Update();
    type_->CopyFunction(this, param);
    return CK_OK;
}

CKBOOL CKParameter::IsCompatibleWith(CKParameter* param) {
    return param && (type_ == param->type_ ||
                     m_Context->GetParameterManager()->IsTypeCompatible(GetType(), param->GetType()));
}

int CKParameter::GetDataSize() {
    return value_->size;
}

// By CK's own type somebody can write through it.
void* CKParameter::GetReadDataPtr(CKBOOL) {
    return Access::lend(*this);
}

void* CKParameter::GetWriteDataPtr() {
    return Access::lend(*this);
}

void* CKParameter::Lend(CKLoan how, CKBOOL update) {
    if (how == CKLoan::Read)
        return const_cast<std::uint8_t*>(Access::read(*this, update != FALSE));
    return how == CKLoan::Edit ? GetReadDataPtr(update) : GetWriteDataPtr();
}

int* CKLend::Count(CKObject* of) {
    return of ? &Access::engine(of->GetCKContext()).lent : nullptr;
}

CKERROR CKParameter::SetStringValue(CKSTRING Value) {
    if (!type_ || !type_->Valid || !type_->StringFunction)
        return CKERR_INVALIDOPERATION;
    if (!Value)
        return type_->StringFunction(this, nullptr, TRUE);
    XString text(Value);  // the function may write into it
    return type_->StringFunction(this, text.Str(), TRUE);
}

int CKParameter::GetStringValue(char* Value, CKBOOL) {
    if (type_ && type_->Valid && type_->StringFunction)
        return type_->StringFunction(this, Value, FALSE);
    if (Value)
        *Value = '\0';
    return 0;
}

CKParameterType CKParameter::GetType() {
    return type_ ? type_->Index : -1;
}

// The value stays when nothing has to be made or freed with it and one type is derived from the other; else it becomes
// the new type's first one.
void CKParameter::SetType(CKParameterType type) {
    CKParameterManager* const types = m_Context->GetParameterManager();
    CKParameterTypeDesc* const next = types->GetParameterTypeDescription(type);
    CKParameterTypeDesc* const last = type_;
    if (!next || next == last)
        return;
    const bool stays = last && !next->CreateDefaultFunction && !last->DeleteFunction &&
                       (types->IsDerivedFrom(last->Index, next->Index) || types->IsDerivedFrom(next->Index, last->Index)) &&
                       (last->Cid == 0 || CKIsChildClassOf(static_cast<CK_CLASSID>(last->Cid),
                                                           static_cast<CK_CLASSID>(next->Cid)));
    if (!stays && last && last->Valid && last->DeleteFunction)
        last->DeleteFunction(this);
    type_ = next;
    pg::set_param_type(engine_->scripts.module, id_, guid(next->Guid));
    if (!stays)
        Access::start_value(*this);
    else if (!node_->owner)
        engine_->scripts.nodes.retyped(id_);
}

CKGUID CKParameter::GetGUID() {
    return type_ ? type_->Guid : CKGUID();
}

void CKParameter::SetGUID(CKGUID guid) {
    SetType(m_Context->GetParameterManager()->ParameterGuidToType(guid));
}

CK_CLASSID CKParameter::GetParameterClassID() {
    return type_ ? static_cast<CK_CLASSID>(type_->Cid) : 0;
}

void CKParameter::SetOwner(CKObject* o) {
    const pg::Ref owner = Access::entry(o);
    CKObject* const outside = owner ? nullptr : o;
    if (owner_ != outside) {
        owner_ = outside;
        ++engine_->objects_changed;  // a snapshot knows an array's cell by its owner
        engine_->objects_altered.set(m_ID);
    }
    if (owner == node_->owner)
        return;
    pg::Module& m = engine_->scripts.module;
    pg::Batch batch(m);
    pg::touch_entry(m, id_);
    m.param_mut(id_)->owner = owner;
    pg::touch_entry(m, id_);
}

CKObject* CKParameter::GetOwner() {
    return node_->owner ? engine_->object(node_->owner) : owner_;
}

void CKParameter::Enable(CKBOOL act) {
    if (act)
        value_->set_bits(value_->bits() & ~of::ParamDisabled);
    else
        value_->set_bits(value_->bits() | of::ParamDisabled);
}

CKBOOL CKParameter::IsEnabled() {
    return !(value_->bits() & of::ParamDisabled);
}

void CKParameter::MessageDeleteAfterUse(CKBOOL act) {
    if (act)
        CKObject::ModifyObjectFlags(CK_PARAMETEROUT_DELETEAFTERUSE, 0);
    else
        CKObject::ModifyObjectFlags(0, CK_PARAMETEROUT_DELETEAFTERUSE);
}

CKDWORD CKParameter::GetObjectFlags() {
    return CKObject::GetObjectFlags() | (node_->object_flags & ProgramFlags) | (value_->bits() & of::ParamDisabled);
}

void CKParameter::ModifyObjectFlags(CKDWORD add, CKDWORD remove) {
    const CKDWORD flags = (GetObjectFlags() | add) & ~remove;
    pg::set_object_flags(engine_->scripts.module, id_, ProgramFlags, flags);
    Enable(!(flags & of::ParamDisabled));
    const CKDWORD mine = flags & ~(ProgramFlags | of::ParamDisabled);
    CKObject::ModifyObjectFlags(mine, ~mine);
}

CKBOOL CKParameter::ForgetType(CKContext* context, CKParameterTypeDesc* type) {
    if (!type)
        return FALSE;
    const reck2::own::Engine& engine = Access::engine(context);
    bool found = false;
    for (std::uint32_t i = 0; i < engine.scripts.module.entry_count(); ++i)
        if (CKObject* o = engine.object(engine.scripts.module.entry(i)))
            found |= Access::forget_type(*o, type);
    return found;
}

bool Access::forget_type(CKObject& o, const CKParameterTypeDesc* type) {
    const pg::Ref entry = Access::entry(&o);
    Engine& engine = Access::engine(o.m_Context);
    pg::Module& m = engine.scripts.module;
    if (const pg::ParamId id = m.as_param(entry); id && static_cast<CKParameter&>(o).type_ == type) {
        static_cast<CKParameter&>(o).type_ = nullptr;
        return pg::set_param_type(m, id, {});
    }
    if (const pg::ParamInId id = m.as_param_in(entry); id && static_cast<CKParameterIn&>(o).type_ == type) {
        static_cast<CKParameterIn&>(o).type_ = nullptr;
        return pg::set_param_in_type(m, id, {}, false, std::nullopt);
    }
    return false;
}

// ---- CKParameterOut

CKParameterOut::CKParameterOut(CKContext* Context, CKSTRING name) : CKParameter(Context, name) {
    engine_->scripts.module.param_mut(id_)->cls = pg::ParamClass::Out;
}

CKParameterOut::~CKParameterOut() = default;

CK_CLASSID CKParameterOut::GetClassID() {
    return m_ClassID;
}

CKERROR CKParameterOut::GetValue(void* buf, CKBOOL update) {
    if (update && (node_->object_flags & of::ParamOutParamOp))
        Update();
    return CKParameter::GetValue(buf, FALSE);
}

CKERROR CKParameterOut::SetValue(const void* buf, int size) {
    const CKERROR result = CKParameter::SetValue(buf, size);
    if (result == CK_OK)
        DataChanged();
    return result;
}

CKERROR CKParameterOut::SetValueOnly(const void* buf, int size) {
    return CKParameter::SetValue(buf, size);
}

CKERROR CKParameterOut::CopyValue(CKParameter* param, CKBOOL UpdateParam) {
    const CKERROR result = CKParameter::CopyValue(param, UpdateParam);
    if (result == CK_OK)
        DataChanged();
    return result;
}

void* CKParameterOut::GetReadDataPtr(CKBOOL update) {
    if (update && (node_->object_flags & of::ParamOutParamOp))
        Update();
    return CKParameter::GetReadDataPtr(TRUE);
}

int CKParameterOut::GetStringValue(char* Value, CKBOOL update) {
    if (update && (node_->object_flags & of::ParamOutParamOp))
        Update();
    return CKParameter::GetStringValue(Value, update);
}

// By position, because a copy may run code that changes the list.
void CKParameterOut::DataChanged() {
    for (int i = 0; i < GetDestinationCount(); ++i)
        if (CKParameter* const destination = GetDestination(i))
            destination->CopyValue(this, FALSE);
}

CKERROR CKParameterOut::AddDestination(CKParameter* param, CKBOOL CheckType) {
    if (!param)
        return CKERR_INVALIDPARAMETER;
    if ((param->GetObjectFlags() & CK_PARAMETERIN_THIS) || (CheckType && !IsCompatibleWith(param)))
        return CKERR_INCOMPATIBLEPARAMETERS;
    if (reck2::own::position(node_->destinations, Access::id(param)) >= 0)
        return CKERR_ALREADYPRESENT;
    // Refused when this output already hears from `param`, directly or through others.
    return pg::add_destination(engine_->scripts.module, id_, Access::id(param))
               ? CK_OK
               : CKERR_INVALIDPARAMETER;
}

void CKParameterOut::RemoveDestination(CKParameter* param) {
    pg::remove_destination(engine_->scripts.module, id_, Access::id(param));
}

int CKParameterOut::GetDestinationCount() {
    return static_cast<int>(node_->destinations.size());
}

CKParameter* CKParameterOut::GetDestination(int pos) {
    return object<CKParameter>(*engine_, reck2::own::at(node_->destinations, pos));
}

void CKParameterOut::RemoveAllDestinations() {
    pg::remove_all_destinations(engine_->scripts.module, id_);
}

void CKParameterOut::Update() {
    if (IsToBeDeleted())
        return;
    if (CKParameterOperation* const operation = CKParameterOperation::Cast(GetOwner()))
        operation->DoOperation();
}

// ---- CKParameterLocal

CKParameterLocal::CKParameterLocal(CKContext* Context, CKSTRING name, int type) : CKParameter(Context, name, type) {}

CKParameterLocal::~CKParameterLocal() = default;

CK_CLASSID CKParameterLocal::GetClassID() {
    return m_ClassID;
}

CKBOOL CKParameterLocal::IsMyselfParameter() {
    return (node_->object_flags & of::ParamThis) != 0;
}

// A "myself" parameter holds the object its owner works on, with that object's type.
void CKParameterLocal::SetAsMyselfParameter(CKBOOL act) {
    if (act) {
        CKObject* const owner = GetOwner();
        CKObject* target = nullptr;
        if (CKBehavior* const behavior = CKBehavior::Cast(owner))
            target = behavior->GetOwner();
        else if (CKIsChildClassOf(owner, CKCID_BEOBJECT))
            target = owner;
        const CKParameterType type =
            target ? m_Context->GetParameterManager()->ClassIDToType(target->GetClassID()) : -1;
        if (type > 0)
            SetType(type);
        else
            SetGUID(CKPGUID_BEOBJECT);
        if (GetDataSize() >= static_cast<int>(sizeof(CK_ID))) {
            const CK_ID id = target ? target->GetID() : 0;
            reck2::state::write(Access::current(*this).data(), &id, sizeof id);
        }
    }
    pg::set_object_flags(engine_->scripts.module, id_, of::ParamThis, act ? of::ParamThis : 0);
}

void CKParameterLocal::SetOwner(CKObject* o) {
    CKParameter::SetOwner(o);
    if (IsMyselfParameter())
        SetAsMyselfParameter(TRUE);
}

CKERROR CKParameterLocal::SetValue(const void* buf, int size) {
    return IsMyselfParameter() ? CKERR_INVALIDPARAMETER : CKParameter::SetValue(buf, size);
}

CKERROR CKParameterLocal::CopyValue(CKParameter* param, CKBOOL UpdateParam) {
    return IsMyselfParameter() ? CKERR_INVALIDPARAMETER : CKParameter::CopyValue(param, UpdateParam);
}

void* CKParameterLocal::GetWriteDataPtr() {
    return IsMyselfParameter() ? nullptr : CKParameter::GetWriteDataPtr();
}

CKERROR CKParameterLocal::SetStringValue(CKSTRING Value) {
    return IsMyselfParameter() ? CKERR_INVALIDPARAMETER : CKParameter::SetStringValue(Value);
}
