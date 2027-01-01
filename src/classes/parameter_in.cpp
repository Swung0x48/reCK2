// CKParameterIn.

#include "access.hpp"

namespace pg = reck2::program;
namespace of = reck2::program::object_flags;
using reck2::own::Access;
using reck2::own::guid;
using reck2::own::object;

CK_CLASSID CKParameterIn::m_ClassID = CKCID_PARAMETERIN;

namespace {

constexpr CKDWORD ProgramFlags = of::ParamThis | of::ParamInShared;

// SetDirectSource and ShareSourceWith: one type is derived from the other, and if the input's is a class, one class
// from the other too.
bool fits(CKParameterManager& types, const CKParameterTypeDesc* in, const CKParameterTypeDesc* source) {
    if (!in || !source)
        return false;
    if (!types.IsDerivedFrom(source->Index, in->Index) && !types.IsDerivedFrom(in->Index, source->Index))
        return false;
    const auto a = static_cast<CK_CLASSID>(in->Cid), b = static_cast<CK_CLASSID>(source->Cid);
    return a == 0 || CKIsChildClassOf(a, b) || CKIsChildClassOf(b, a);
}

}  // namespace

CKParameterIn::CKParameterIn(CKContext* Context, CKSTRING name, int type)
    : CKObject(Context, name), engine_(&Access::engine(Context)) {
    CKParameterManager* const types = Context->GetParameterManager();
    pg::Module& m = engine_->scripts.module;
    id_ = m.as_param_in(engine_->take(pg::Kind::ParamIn));
    if (id_) {
        type_ = types->GetParameterTypeDescription(guid(m.param_in(id_)->type));
    } else {
        type_ = types->GetParameterTypeDescription(type);
        id_ = m.new_param_in(type_ ? guid(type_->Guid) : pg::Guid{}, reck2::own::view(name));
    }
    node_ = m.param_in(id_);
    engine_->hold(id_, *this);
}

CKParameterIn::~CKParameterIn() {
    engine_->release(id_, *this);
}

CK_CLASSID CKParameterIn::GetClassID() {
    return m_ClassID;
}

CKERROR CKParameterIn::GetValue(void* buf) {
    CKParameter* const source = GetRealSource();
    return source ? source->GetValue(buf) : CKERR_NOTINITIALIZED;
}

void* CKParameterIn::GetReadDataPtr() {
    CKParameter* const source = GetRealSource();
    return source ? source->GetReadDataPtr() : nullptr;
}

void* CKParameterIn::Lend(CKLoan how) {
    CKParameter* const source = GetRealSource();
    return source ? CKLend::Parameter(source, how) : nullptr;
}

CKParameterIn* CKParameterIn::GetSharedSource() {
    return node_->is_shared() ? object<CKParameterIn>(*engine_, node_->source) : nullptr;
}

CKParameter* CKParameterIn::GetDirectSource() {
    return node_->is_shared() ? nullptr : object<CKParameter>(*engine_, node_->source);
}

CKParameter* CKParameterIn::GetRealSource() {
    if (!node_->is_shared())
        return object<CKParameter>(*engine_, node_->source);
    const CKParameterIn* in = this;
    // Longer than the program: a circle.
    for (std::uint32_t steps = 0; in && steps <= engine_->scripts.module.entry_count(); ++steps) {
        if (!in->node_->is_shared())
            return object<CKParameter>(*engine_, in->node_->source);
        in = object<CKParameterIn>(*engine_, in->node_->source);
    }
    return nullptr;
}

CKERROR CKParameterIn::SetDirectSource(CKParameter* param) {
    if (param && !fits(*m_Context->GetParameterManager(), type_, param->GetParameterType()))
        return CKERR_INCOMPATIBLEPARAMETERS;
    pg::set_direct_source(engine_->scripts.module, id_, Access::id(param));
    return CK_OK;
}

CKERROR CKParameterIn::ShareSourceWith(CKParameterIn* param) {
    // CK asks for a circle first; the two answers differ only when both are wrong.
    if (param && !pg::may_share(engine_->scripts.module, id_, param->id_))
        return CKERR_INVALIDPARAMETER;
    if (param && !fits(*m_Context->GetParameterManager(), type_, param->type_))
        return CKERR_INCOMPATIBLEPARAMETERS;
    pg::share_source_with(engine_->scripts.module, id_, Access::id(param));
    return CK_OK;
}

// With UpdateSource also what the input reads from, as long as that belongs to the enclosing graph (pg::type_walk).
void CKParameterIn::SetType(CKParameterType type, CKBOOL UpdateSource, CKSTRING NewName) {
    pg::Module& m = engine_->scripts.module;
    CKParameterTypeDesc* const next = m_Context->GetParameterManager()->GetParameterTypeDescription(type);
    const pg::TypeWalk walk = UpdateSource ? pg::type_walk(m, id_) : pg::TypeWalk{{id_}, {}};
    pg::Batch batch(m);
    for (const pg::ParamInId id : walk.inputs) {
        pg::set_param_in_type(m, id, next ? guid(next->Guid) : pg::Guid{}, false, std::nullopt);
        if (CKParameterIn* const in = object<CKParameterIn>(*engine_, id)) {
            in->type_ = next;
            if (NewName)
                in->SetName(NewName, FALSE);
        }
    }
    if (CKParameter* const source = object<CKParameter>(*engine_, walk.local)) {
        source->SetType(type);
        if (NewName)
            source->SetName(NewName, FALSE);
    }
}

void CKParameterIn::SetGUID(CKGUID guid, CKBOOL UpdateSource, CKSTRING NewName) {
    SetType(m_Context->GetParameterManager()->ParameterGuidToType(guid), UpdateSource, NewName);
}

CKParameterType CKParameterIn::GetType() {
    return type_ ? type_->Index : -1;
}

CKGUID CKParameterIn::GetGUID() {
    return type_ ? type_->Guid : CKGUID();
}

void CKParameterIn::SetOwner(CKObject* o) {
    const pg::Ref owner = Access::entry(o);
    owner_ = owner ? nullptr : o;
    pg::set_param_in_owner(engine_->scripts.module, id_, owner);
}

CKObject* CKParameterIn::GetOwner() {
    return node_->owner ? engine_->object(node_->owner) : owner_;
}

void CKParameterIn::Enable(CKBOOL act) {
    if (act)
        reck2::state::write(bits_, *bits_ & ~of::ParamDisabled);
    else
        reck2::state::write(bits_, *bits_ | of::ParamDisabled);
}

CKBOOL CKParameterIn::IsEnabled() {
    return !(*bits_ & of::ParamDisabled);
}

CKDWORD CKParameterIn::GetObjectFlags() {
    return CKObject::GetObjectFlags() | (node_->object_flags & ProgramFlags) | *bits_;
}

void CKParameterIn::ModifyObjectFlags(CKDWORD add, CKDWORD remove) {
    const CKDWORD flags = (GetObjectFlags() | add) & ~remove;
    pg::set_object_flags(engine_->scripts.module, id_, ProgramFlags, flags);
    Enable(!(flags & of::ParamDisabled));
    const CKDWORD mine = flags & ~(ProgramFlags | of::ParamDisabled);
    CKObject::ModifyObjectFlags(mine, ~mine);
}
