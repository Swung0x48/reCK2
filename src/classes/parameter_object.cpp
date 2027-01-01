// The object services of CKParameter, CKParameterOut and CKParameterLocal. They follow src/CKParameter.cpp,
// src/CKParameterOut.cpp and src/CKParameterLocal.cpp of doyaGu's CK2 (https://github.com/doyaGu/CK2, Apache License
// 2.0), at Swung0x48/CK2 50fb908; this file stays under that license. Changed by reCK2: what they read and write is the
// program module and the values of the scripts' state.

#include <cstring>
#include <memory>

#include "services.hpp"

namespace pg = reck2::program;
namespace of = reck2::program::object_flags;
using reck2::own::Access;
using reck2::own::guid;

namespace {

// How the value of a parameter lies in its chunk, behind the type's GUID.
enum Form : CKDWORD {
    ByType = 0,    // a chunk the type's own function reads
    Bytes = 1,
    Object = 2,
    Nothing = 3,   // what an operation computes
    // Any other word is the first half of a manager's GUID, and a number of that manager follows.
};

CKGUID newer(CKGUID type) {
    if (type == CKPGUID_OLDMESSAGE)
        return CKPGUID_MESSAGE;
    if (type == CKPGUID_OLDATTRIBUTE)
        return CKPGUID_ATTRIBUTE;
    if (type == CKPGUID_ID)
        return CKPGUID_OBJECT;
    if (type == CKPGUID_OLDTIME)
        return CKPGUID_TIME;
    return type;
}

// The bytes of a chunk whose type may be one of the first files'.
CKERROR load_bytes(CKParameter& p, CKStateChunk& chunk, CKGUID saved) {
    CKContext* const context = p.GetCKContext();
    char* read = nullptr;
    const int size = chunk.ReadBuffer(reinterpret_cast<void**>(&read));
    const std::unique_ptr<char[]> bytes(read);
    char* const text = read ? read : const_cast<char*>("");
    if (saved == CKPGUID_OLDMESSAGE) {
        const CKMessageType message = context->GetMessageManager()->AddMessageType(text);
        return p.SetValue(&message, sizeof message);
    }
    if (saved == CKPGUID_OLDATTRIBUTE) {
        const CKAttributeType attribute = context->GetAttributeManager()->GetAttributeTypeByName(text);
        return p.SetValue(&attribute, sizeof attribute);
    }
    const CKDWORD type = p.GetParameterType()->dwFlags;
    if (read && size > 0 && size % 4 == 0 && !(type & CKPARAMETERTYPE_NOENDIANCONV))
        CKConvertEndianArray32(read, size / 4);
    if (saved == CKPGUID_OLDTIME) {
        float time = 0.0f;
        if (read && size >= static_cast<int>(sizeof time))
            std::memcpy(&time, read, sizeof time);
        return p.SetValue(&time, sizeof time);
    }
    if ((type & CKPARAMETERTYPE_VARIABLESIZE) || (read && size > 0))
        p.SetValue(read, size);
    return CK_OK;
}

}  // namespace

// ---- CKParameter

void CKParameter::PreSave(CKFile* file, CKDWORD flags) {
    CKObject::PreSave(file, flags);
    const CKGUID type = GetGUID();
    if (type == CKPGUID_STATE || type == CKPGUID_CRITICALSECTION || type == CKPGUID_SYNCHRO)
        file->SaveObject(GetValueObject(TRUE), flags);
}

CKStateChunk* CKParameter::Save(CKFile* file, CKDWORD flags) {
    CKStateChunk* const base = CKObject::Save(file, flags);
    CKStateChunk* const chunk = CreateCKStateChunk(CKCID_PARAMETER, file);
    chunk->StartWrite();
    chunk->AddChunkAndDelete(base);
    chunk->WriteIdentifier(CK_STATESAVE_PARAMETEROUT_VAL);
    chunk->WriteGuid(GetGUID());
    if (m_ObjectFlags & CK_OBJECT_ONLYFORFILEREFERENCE) {
        // its type and no value
    } else if ((node_->object_flags & of::ParamOutParamOp) || !type_) {
        chunk->WriteDword(Nothing);
    } else if (type_->Saver_Manager.IsValid()) {
        int number = -1;
        GetValue(&number, TRUE);
        chunk->WriteManagerInt(type_->Saver_Manager, number);
    } else if (type_->SaveLoadFunction) {
        chunk->WriteDword(ByType);
        CKStateChunk* value = nullptr;
        type_->SaveLoadFunction(this, &value, FALSE);
        chunk->WriteSubChunk(value);
        delete value;
    } else if (CKIsChildClassOf(GetParameterClassID(), CKCID_OBJECT)) {
        chunk->WriteDword(Object);
        chunk->WriteObject(GetValueObject(TRUE));
    } else {
        chunk->WriteDword(Bytes);
        if (type_->Guid == CKPGUID_PARAMETERTYPE) {  // a type's number is another one in another program
            CKParameterType type = -1;
            if (value_->size >= static_cast<int>(sizeof type))
                std::memcpy(&type, value_->data(), sizeof type);
            chunk->WriteGuid(m_Context->GetParameterManager()->ParameterTypeToGuid(type));
        } else {
            chunk->WriteBuffer(value_->size, Access::lend(*this));  // it takes no const
        }
    }
    if (GetClassID() == CKCID_PARAMETER)
        chunk->CloseChunk();
    else
        chunk->UpdateDataSize();
    return chunk;
}

// The marks of a local parameter are read here too: the program then hears of each only when it is another one.
CKERROR CKParameter::Load(CKStateChunk* chunk, CKFile* file) {
    if (!chunk)
        return CKERR_INVALIDPARAMETER;
    CKObject::Load(chunk, file);
    const bool local = GetClassID() == CKCID_PARAMETERLOCAL;
    const bool myself = local && chunk->SeekIdentifier(CK_STATESAVE_PARAMETEROUT_MYSELF);
    const bool setting = local && chunk->SeekIdentifier(CK_STATESAVE_PARAMETEROUT_ISSETTING);
    pg::set_object_flags(engine_->scripts.module, id_, of::ParamThis | of::ParamOutSettings,
                         (myself ? of::ParamThis : 0) | (setting ? of::ParamOutSettings : 0));
    m_ObjectFlags &= ~static_cast<CKDWORD>(CK_PARAMETEROUT_DELETEAFTERUSE);
    Enable(TRUE);
    if (!chunk->SeekIdentifier(CK_STATESAVE_PARAMETEROUT_VAL))
        return CK_OK;

    CKParameterManager* const types = m_Context->GetParameterManager();
    const CKGUID saved = chunk->ReadGuid();
    const CKGUID type = newer(saved);
    if (!type_ || type_->Guid != type || type_->DefaultSize != value_->size) {
        if (type_ && type_->Valid && type_->DeleteFunction)
            type_->DeleteFunction(this);
        type_ = types->GetParameterTypeDescription(type);
        const pg::Guid known = type_ ? guid(type_->Guid) : pg::Guid{};
        if (known != node_->type)
            pg::set_param_type(engine_->scripts.module, id_, known);
        if (type_)
            Access::start_value(*this);
        else
            engine_->scripts.nodes.resize(id_, 0);
    }
    const CKDWORD form = chunk->ReadDword();
    if (!type_) {
        m_Context->OutputToConsoleExBeep(
            const_cast<CKSTRING>("%s : Unknown Parameter Type (DLL declaring this parameter may be missing)"), m_Name);
        return CKERR_INVALIDPARAMETERTYPE;
    }
    if (form == Nothing)
        return CK_OK;
    if (form == ByType && type_->SaveLoadFunction) {
        CKStateChunk* value = chunk->ReadSubChunk();
        type_->SaveLoadFunction(this, &value, TRUE);
        delete value;
        return CK_OK;
    }
    if (form != Bytes) {
        if (form != Object)
            chunk->ReadInt();  // the other half of the manager's GUID
        const CK_ID number = form == Object ? chunk->ReadObjectID() : chunk->ReadDword();
        SetValue(&number, sizeof number);
        return CK_OK;
    }
    if (type == CKPGUID_PARAMETERTYPE) {
        const CKParameterType number = types->ParameterGuidToType(chunk->ReadGuid());
        SetValue(&number, sizeof number);
        return CK_OK;
    }
    load_bytes(*this, *chunk, saved);
    return CK_OK;
}

void CKParameter::CheckPostDeletion() {
    if (type_ && type_->CheckFunction)
        type_->CheckFunction(this);
}

int CKParameter::GetMemoryOccupation() {
    return CKObject::GetMemoryOccupation() + static_cast<int>(sizeof(CKParameter) - sizeof(CKObject)) + value_->size;
}

CKBOOL CKParameter::IsObjectUsed(CKObject* o, CK_CLASSID cid) {
    return CKObject::IsObjectUsed(o, cid);
}

CKERROR CKParameter::PrepareDependencies(CKDependenciesContext& context) {
    if (const CKERROR err = CKObject::PrepareDependencies(context); err != CK_OK)
        return err;
    if (context.IsInMode(CK_DEPENDENCIES_DELETE) && type_ && type_->Valid && type_->DeleteFunction) {
        type_->DeleteFunction(this);
        Access::forget_type(*this, type_);
    } else if (context.IsInMode(CK_DEPENDENCIES_BUILD)) {
        if (GetParameterClassID())
            if (CKObject* const o = CKParameter::GetValueObject(FALSE))
                o->PrepareDependencies(context);
        if (GetGUID() == CKPGUID_OBJECTARRAY) {
            XObjectArray* objects = nullptr;
            CKParameter::GetValue(&objects, FALSE);
            if (objects)
                objects->Prepare(context);
        }
    }
    return context.FinishPrepareDependencies(this, m_ClassID);
}

CKERROR CKParameter::RemapDependencies(CKDependenciesContext& context) {
    if (const CKERROR err = CKObject::RemapDependencies(context); err != CK_OK)
        return err;
    pg::Module& m = engine_->scripts.module;
    reck2::own::remap_owner(*engine_, context, m.param_mut(id_)->owner, owner_);
    pg::touch_entry(m, id_);
    if (GetParameterClassID() && value_->size >= static_cast<int>(sizeof(CK_ID))) {
        CK_ID id;
        std::memcpy(&id, value_->data(), sizeof id);
        id = context.RemapID(id);
        reck2::state::write(Access::current(*this).data(), &id, sizeof id);
    } else if (GetGUID() == CKPGUID_OBJECTARRAY) {
        XObjectArray* objects = nullptr;
        CKParameter::GetValue(&objects, FALSE);
        if (objects)
            objects->Remap(context);
    }
    return CK_OK;
}

CKERROR CKParameter::Copy(CKObject& o, CKDependenciesContext& context) {
    if (const CKERROR err = CKObject::Copy(o, context); err != CK_OK)
        return err;
    CKParameter& from = static_cast<CKParameter&>(o);
    const CKDWORD flags = from.GetObjectFlags() & CK_OBJECT_PARAMMASK;
    ModifyObjectFlags(flags, CK_OBJECT_PARAMMASK & ~flags);
    SetType(from.GetType());
    CopyValue(&from, FALSE);
    engine_->scripts.module.param_mut(id_)->owner = from.node_->owner;
    owner_ = from.owner_;
    return CK_OK;
}

CKSTRING CKParameter::GetClassName() {
    return const_cast<CKSTRING>("Parameter");
}

int CKParameter::GetDependenciesCount(int mode) {
    return CKObject::GetDependenciesCount(mode);
}

CKSTRING CKParameter::GetDependencies(int i, int mode) {
    return CKObject::GetDependencies(i, mode);
}

void CKParameter::Register() {
    CKCLASSNOTIFYFROM(CKParameter, CKObject);
    CKCLASSDEFAULTOPTIONS(CKParameter, CK_DEPENDENCIES_COPY);
}

CKParameter* CKParameter::CreateInstance(CKContext* Context) {
    return new CKParameter(Context);
}

// ---- CKParameterOut

void CKParameterOut::PreSave(CKFile* file, CKDWORD flags) {
    CKParameter::PreSave(file, flags);
    for (const pg::Ref destination : node_->destinations)
        file->SaveObjectAsReference(engine_->object(destination));
}

CKStateChunk* CKParameterOut::Save(CKFile* file, CKDWORD flags) {
    CKStateChunk* const base = CKParameter::Save(file, flags);
    CKStateChunk* const chunk = CreateCKStateChunk(CKCID_PARAMETEROUT, file);
    chunk->StartWrite();
    chunk->AddChunkAndDelete(base);
    if (!node_->destinations.empty()) {
        chunk->WriteIdentifier(CK_STATESAVE_PARAMETEROUT_DESTINATIONS);
        chunk->WriteInt(GetDestinationCount());
        for (const pg::Ref destination : node_->destinations)
            chunk->WriteObject(engine_->object(destination));
    }
    chunk->CloseChunk();
    return chunk;
}

CKERROR CKParameterOut::Load(CKStateChunk* chunk, CKFile* file) {
    if (!chunk)
        return CKERR_INVALIDPARAMETER;
    // As the original, not doyaGu's: a value of an unknown type is an error, and the destinations are read all the same.
    const CKERROR result = CKParameter::Load(chunk, file);
    if (!chunk->SeekIdentifier(CK_STATESAVE_PARAMETEROUT_DESTINATIONS))
        return result;
    std::vector<pg::ParamId> saved;
    for (int left = chunk->ReadInt(); left > 0; --left) {
        pg::ParamId id;
        reck2::own::read(*engine_, m_Context, *chunk, id);
        if (id)
            saved.push_back(id);
    }
    if (saved == node_->destinations)
        return result;
    pg::Batch batch(engine_->scripts.module);
    RemoveAllDestinations();
    for (const pg::Ref id : saved)
        AddDestination(static_cast<CKParameter*>(engine_->object(id)), FALSE);
    return result;
}

// Inside a script that stays: out of the lists of its owner and of every graph above, and out of its operation.
void CKParameterOut::PreDelete() {
    CKObject::PreDelete();
    pg::Module& m = engine_->scripts.module;
    const pg::Operation* const operation = m.operation(m.as_operation(node_->owner));
    const pg::BehaviorId home = operation ? operation->owner : m.as_behavior(node_->owner);
    CKBehavior* const behavior = reck2::own::object<CKBehavior>(*engine_, home);
    CKBehavior* const script = behavior ? behavior->GetOwnerScript() : nullptr;
    if (!script || script->IsToBeDeleted())
        return;
    pg::Batch batch(m);
    if (operation && operation->out == id_) {
        m.operation_mut(m.as_operation(node_->owner))->out = {};
        m.touch(home);
    }
    for (CKBehavior* b = behavior; b; b = b->GetParent())
        if (!b->IsToBeDeleted() && reck2::own::erase(m.behavior_mut(Access::id(b))->output_params, id_))
            m.touch(Access::id(b));
}

void CKParameterOut::CheckPreDeletion() {
    CKObject::CheckPreDeletion();
    const auto goes = [this](pg::ParamId id) { return !reck2::own::stays(*engine_, id); };
    if (std::none_of(node_->destinations.begin(), node_->destinations.end(), goes))
        return;
    pg::Module& m = engine_->scripts.module;
    std::erase_if(m.param_mut(id_)->destinations, goes);
    pg::touch_entry(m, id_);
}

int CKParameterOut::GetMemoryOccupation() {
    return CKParameter::GetMemoryOccupation() + static_cast<int>(node_->destinations.size() * sizeof(pg::ParamId));
}

CKBOOL CKParameterOut::IsObjectUsed(CKObject* o, CK_CLASSID cid) {
    return reck2::own::lists(node_->destinations, Access::entry(o)) ? TRUE : CKParameter::IsObjectUsed(o, cid);
}

CKERROR CKParameterOut::PrepareDependencies(CKDependenciesContext& context) {
    if (const CKERROR err = CKParameter::PrepareDependencies(context); err != CK_OK)
        return err;
    return context.FinishPrepareDependencies(this, m_ClassID);
}

CKERROR CKParameterOut::RemapDependencies(CKDependenciesContext& context) {
    if (const CKERROR err = CKParameter::RemapDependencies(context); err != CK_OK)
        return err;
    reck2::own::remap(*engine_, context, engine_->scripts.module.param_mut(id_)->destinations);
    return CK_OK;
}

// The destinations AddDestination takes. Nothing leads to the copy yet, so there is no circle to look for.
CKERROR CKParameterOut::Copy(CKObject& o, CKDependenciesContext& context) {
    if (const CKERROR err = CKParameter::Copy(o, context); err != CK_OK)
        return err;
    std::vector<pg::ParamId> destinations;
    for (const pg::ParamId id : static_cast<CKParameterOut&>(o).node_->destinations) {
        CKParameter* const p = reck2::own::object<CKParameter>(*engine_, id);
        if (p && !(p->GetObjectFlags() & CK_PARAMETERIN_THIS) && IsCompatibleWith(p))
            destinations.push_back(id);
    }
    engine_->scripts.module.param_mut(id_)->destinations = std::move(destinations);
    return CK_OK;
}

CKSTRING CKParameterOut::GetClassName() {
    return const_cast<CKSTRING>("Parameter Out");
}

int CKParameterOut::GetDependenciesCount(int mode) {
    return CKObject::GetDependenciesCount(mode);
}

CKSTRING CKParameterOut::GetDependencies(int i, int mode) {
    return CKObject::GetDependencies(i, mode);
}

void CKParameterOut::Register() {
    CKCLASSDEFAULTOPTIONS(CKParameterOut, CK_DEPENDENCIES_COPY);
}

CKParameterOut* CKParameterOut::CreateInstance(CKContext* Context) {
    return new CKParameterOut(Context);
}

// ---- CKParameterLocal

CKStateChunk* CKParameterLocal::Save(CKFile* file, CKDWORD flags) {
    const bool myself = IsMyselfParameter() != FALSE;
    CKStateChunk* const base = myself ? CKObject::Save(file, flags) : CKParameter::Save(file, flags);
    CKStateChunk* const chunk = CreateCKStateChunk(CKCID_PARAMETERLOCAL, file);
    chunk->StartWrite();
    chunk->AddChunkAndDelete(base);
    if (myself)
        chunk->WriteIdentifier(CK_STATESAVE_PARAMETEROUT_MYSELF);
    if (node_->object_flags & of::ParamOutSettings)
        chunk->WriteIdentifier(CK_STATESAVE_PARAMETEROUT_ISSETTING);
    chunk->CloseChunk();
    return chunk;
}

CKERROR CKParameterLocal::Load(CKStateChunk* chunk, CKFile* file) {
    if (!chunk)
        return CKERR_INVALIDPARAMETER;
    if (const CKERROR err = CKParameter::Load(chunk, file); err != CK_OK)
        return err;
    if (IsMyselfParameter())
        SetAsMyselfParameter(TRUE);
    return CK_OK;
}

void CKParameterLocal::PreDelete() {
    CKObject::PreDelete();
    pg::Module& m = engine_->scripts.module;
    pg::Behavior* const owner = m.behavior_mut(m.as_behavior(node_->owner));
    if (owner && reck2::own::stays(*engine_, node_->owner) && reck2::own::erase(owner->local_params, id_))
        pg::touch_entry(m, id_);
}

int CKParameterLocal::GetMemoryOccupation() {
    return CKParameter::GetMemoryOccupation();
}

CKERROR CKParameterLocal::PrepareDependencies(CKDependenciesContext& context) {
    if (const CKERROR err = CKParameter::PrepareDependencies(context); err != CK_OK)
        return err;
    return context.FinishPrepareDependencies(this, m_ClassID);
}

CKERROR CKParameterLocal::RemapDependencies(CKDependenciesContext& context) {
    return CKParameter::RemapDependencies(context);
}

CKERROR CKParameterLocal::Copy(CKObject& o, CKDependenciesContext& context) {
    return CKParameter::Copy(o, context);
}

CKSTRING CKParameterLocal::GetClassName() {
    return const_cast<CKSTRING>("Parameter Local");
}

int CKParameterLocal::GetDependenciesCount(int mode) {
    return CKParameter::GetDependenciesCount(mode);
}

CKSTRING CKParameterLocal::GetDependencies(int i, int mode) {
    return CKParameter::GetDependencies(i, mode);
}

void CKParameterLocal::Register() {
    CKCLASSDEFAULTOPTIONS(CKParameterLocal, CK_DEPENDENCIES_COPY);
}

CKParameterLocal* CKParameterLocal::CreateInstance(CKContext* Context) {
    return new CKParameterLocal(Context);
}
