// CKParameterOperation.

#include <cstring>

#include "access.hpp"

namespace pg = reck2::program;
using reck2::own::Access;
using reck2::own::guid;
using reck2::own::object;

CK_ID CKParameterOperation::m_ClassID = CKCID_PARAMETEROPERATION;

CKParameterOperation::CKParameterOperation(CKContext* Context, CKSTRING name)
    : CKObject(Context, name), engine_(&Access::engine(Context)) {
    pg::Module& m = engine_->scripts.module;
    id_ = m.as_operation(engine_->take(pg::Kind::Operation));
    if (!id_)
        id_ = m.new_operation(reck2::own::view(name));
    node_ = m.operation(id_);
    engine_->hold(id_, *this);
}

CKParameterOperation::CKParameterOperation(CKContext* Context, CKSTRING name, CKGUID OpGuid, CKGUID ResGuid,
                                           CKGUID P1Guid, CKGUID P2Guid)
    : CKParameterOperation(Context, name) {
    Reconstruct(name, OpGuid, ResGuid, P1Guid, P2Guid);
}

CKParameterOperation::~CKParameterOperation() {
    engine_->release(id_, *this);
}

CK_CLASSID CKParameterOperation::GetClassID() {
    return static_cast<CK_CLASSID>(m_ClassID);
}

CKParameterIn* CKParameterOperation::GetInParameter1() {
    return object<CKParameterIn>(*engine_, node_->in1);
}

CKParameterIn* CKParameterOperation::GetInParameter2() {
    return object<CKParameterIn>(*engine_, node_->in2);
}

CKParameterOut* CKParameterOperation::GetOutParameter() {
    return object<CKParameterOut>(*engine_, node_->out);
}

CKBehavior* CKParameterOperation::GetOwner() {
    return object<CKBehavior>(*engine_, node_->owner);
}

void CKParameterOperation::SetOwner(CKBehavior* beh) {
    pg::set_operation_owner(engine_->scripts.module, id_, Access::id(beh));
}

CKGUID CKParameterOperation::GetOperationGuid() {
    return guid(node_->operation);
}

CK_PARAMETEROPERATION CKParameterOperation::GetOperationFunction() {
    return function_;
}

CKERROR CKParameterOperation::DoOperation() {
    CKParameterIn* const in1 = GetInParameter1();
    CKParameterIn* const in2 = GetInParameter2();
    CKParameterOut* const out = GetOutParameter();
    if (!function_) {
        if (in1 && out)
            out->CopyValue(in1->GetRealSource(), TRUE);
        return CKERR_NOTINITIALIZED;
    }
    const auto unfed = [](CKParameterIn* in) { return in && in->GetGUID() != CKPGUID_NONE && !in->GetRealSource(); };
    if (unfed(in1) || unfed(in2))
        return CKERR_NOTINITIALIZED;
    function_(m_Context, out, swapped_ ? in2 : in1, swapped_ ? in1 : in2);
    if (out)
        out->DataChanged();
    return CK_OK;
}

// CK does not look at the name it is given: Update names the operation.
void CKParameterOperation::Reconstruct(CKSTRING, CKGUID opguid, CKGUID ResGuid, CKGUID p1Guid, CKGUID p2Guid) {
    pg::Module& m = engine_->scripts.module;
    pg::Batch batch(m);
    m.operation_mut(id_)->operation = guid(opguid);
    const CKBOOL dynamic = IsDynamic();
    const auto input = [&](CKParameterIn* in, CKGUID type) {
        if (in)
            in->SetGUID(type);
        else
            in = m_Context->CreateCKParameterIn(nullptr, type, dynamic);
        return Access::id(in);
    };
    const pg::ParamInId in1 = input(GetInParameter1(), p1Guid);
    const pg::ParamInId in2 = input(GetInParameter2(), p2Guid);
    CKParameterOut* out = GetOutParameter();
    if (out)
        out->SetGUID(ResGuid);
    else
        out = m_Context->CreateCKParameterOut(nullptr, ResGuid, dynamic);
    pg::set_operation_params(m, id_, in1, in2, Access::id(out));
    Update();
}

void CKParameterOperation::Update() {
    CKParameterManager* const types = m_Context->GetParameterManager();
    pg::Module& m = engine_->scripts.module;
    pg::Batch batch(m);
    const CKGUID operation = GetOperationGuid();
    SetName(types->OperationGuidToName(operation), TRUE);

    const auto name = [](CKObject* o, const char* fixed) {
        if (!o->GetName())
            o->SetName(const_cast<char*>(fixed), TRUE);
        reck2::own::share_name(*o, fixed);
    };
    CKGUID in1 = CKPGUID_NONE, in2 = CKPGUID_NONE, result = CKPGUID_NONE;
    if (CKParameterIn* const p = GetInParameter1()) {
        p->SetOwner(this);
        name(p, "Pin 0");
        in1 = p->GetGUID();
    }
    if (CKParameterIn* const p = GetInParameter2()) {
        p->SetOwner(this);
        name(p, "Pin 1");
        in2 = p->GetGUID();
    }
    if (CKParameterOut* const p = GetOutParameter()) {
        p->SetOwner(this);
        p->ModifyObjectFlags(CK_PARAMETEROUT_PARAMOP, 0);
        name(p, "Pout 0");
        result = p->GetGUID();
    }

    function_ = types->GetOperationFunction(operation, result, in1, in2);
    swapped_ = false;
    if (!function_) {
        function_ = types->GetOperationFunction(operation, result, in2, in1);
        swapped_ = function_ != nullptr;
    }
}
