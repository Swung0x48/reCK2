// The object services of CKParameterIn. They follow src/CKParameterIn.cpp of doyaGu's CK2
// (https://github.com/doyaGu/CK2, Apache License 2.0), at Swung0x48/CK2 18ad761; this file stays under that licence.
// Changed by reCK2: what they read and write is the program module.

#include "services.hpp"

namespace pg = reck2::program;
namespace of = reck2::program::object_flags;
using reck2::own::Access;
using reck2::own::guid;

void CKParameterIn::PreSave(CKFile* file, CKDWORD flags) {
    CKObject::PreSave(file, flags);
    file->SaveObjectAsReference(GetRealSource());
}

CKStateChunk* CKParameterIn::Save(CKFile* file, CKDWORD flags) {
    CKStateChunk* const base = CKObject::Save(file, flags);
    CKStateChunk* const chunk = CreateCKStateChunk(CKCID_PARAMETERIN, file);
    chunk->StartWrite();
    chunk->AddChunkAndDelete(base);
    chunk->WriteIdentifier(node_->is_shared() ? CK_STATESAVE_PARAMETERIN_DATASHARED
                                              : CK_STATESAVE_PARAMETERIN_DATASOURCE);
    chunk->WriteGuid(GetGUID());
    chunk->WriteObject(engine_->object(node_->source));
    if (!IsEnabled())
        chunk->WriteIdentifier(CK_STATESAVE_PARAMETERIN_DISABLED);
    chunk->CloseChunk();
    return chunk;
}

// Of a source or a shared input only one is there. The files from data version 1 on have both under one identifier; the
// first files an identifier for each.
CKERROR CKParameterIn::Load(CKStateChunk* chunk, CKFile* file) {
    if (!chunk)
        return CKERR_INVALIDPARAMETER;
    CKObject::Load(chunk, file);

    CKParameterTypeDesc* type = type_;
    CKObject* owner = GetOwner();
    pg::ParamId source;
    pg::ParamInId shared;
    bool shares = false;
    const auto read_type = [&] {
        CKGUID saved = chunk->ReadGuid();
        if (saved == CKPGUID_OLDMESSAGE)
            saved = CKPGUID_MESSAGE;
        else if (saved == CKPGUID_OLDATTRIBUTE)
            saved = CKPGUID_ATTRIBUTE;
        else if (saved == CKPGUID_OLDTIME)
            saved = CKPGUID_TIME;
        type = m_Context->GetParameterManager()->GetParameterTypeDescription(saved);
    };
    const auto read = [&](auto& id) { reck2::own::read(*engine_, m_Context, *chunk, id); };
    const int version = chunk->GetDataVersion();
    if (version >= 1) {
        shares = chunk->SeekIdentifier(CK_STATESAVE_PARAMETERIN_DATASHARED);
        if (shares || chunk->SeekIdentifier(CK_STATESAVE_PARAMETERIN_DATASOURCE)) {
            read_type();
            if (version < 5)
                chunk->ReadObjectID();  // the owner
            if (shares)
                read(shared);
            else
                read(source);
        } else if (chunk->SeekIdentifier(CK_STATESAVE_PARAMETERIN_DEFAULTDATA)) {
            read_type();
            owner = chunk->ReadObject(m_Context);
            // A source is dropped, as the other implementation does (docs/spec/load-dump.md, section 4: the original
            // keeps it but marks it as a shared input).
            read(source);
            read(shared);
            shares = !source;
            source = {};
        }
    } else {
        if (chunk->SeekIdentifier(CK_STATESAVE_PARAMETERIN_DEFAULTDATA))
            read_type();
        if (chunk->SeekIdentifier(CK_STATESAVE_PARAMETERIN_OWNER))
            owner = chunk->ReadObject(m_Context);
        if (chunk->SeekIdentifier(CK_STATESAVE_PARAMETERIN_INSHARED))
            read(shared);
        shares = static_cast<bool>(shared);
        if (!shares && chunk->SeekIdentifier(CK_STATESAVE_PARAMETERIN_OUTSOURCE))
            read(source);
    }
    Enable(version < 1 || !chunk->SeekIdentifier(CK_STATESAVE_PARAMETERIN_DISABLED));

    type_ = type;
    pg::ParamIn next = *node_;
    next.type = type ? guid(type->Guid) : pg::Guid{};
    next.owner = Access::entry(owner);
    next.source = shares ? pg::Ref(shared) : pg::Ref(source);
    next.object_flags = (next.object_flags & ~(of::ParamThis | of::ParamInShared)) | (shares ? of::ParamInShared : 0);
    owner_ = next.owner ? nullptr : owner;
    if (next == *node_)
        return CK_OK;
    pg::Module& m = engine_->scripts.module;
    pg::Batch batch(m);
    pg::touch_entry(m, id_);
    *m.param_in_mut(id_) = std::move(next);
    pg::touch_entry(m, id_);
    return CK_OK;
}

// Out of its operation, or out of the lists of its owner and of every graph above.
void CKParameterIn::PreDelete() {
    if (!reck2::own::stays(*engine_, node_->owner))
        return;
    pg::Module& m = engine_->scripts.module;
    if (pg::Operation* const operation = m.operation_mut(m.as_operation(node_->owner))) {
        if (operation->in1 == id_)
            operation->in1 = {};
        if (operation->in2 == id_)
            operation->in2 = {};
        m.touch(operation->owner);
        return;
    }
    pg::Batch batch(m);
    pg::Behavior* b;
    for (pg::BehaviorId at = m.as_behavior(node_->owner); (b = m.behavior_mut(at)); at = b->parent) {
        const bool was_target = b->target == id_;
        if (was_target)
            b->target = {};
        if (reck2::own::erase(b->input_params, id_) || was_target)
            m.touch(at);
    }
}

void CKParameterIn::CheckPreDeletion() {
    if (!node_->source || reck2::own::stays(*engine_, node_->source))
        return;
    pg::Module& m = engine_->scripts.module;
    m.param_in_mut(id_)->source = {};
    pg::touch_entry(m, id_);
}

int CKParameterIn::GetMemoryOccupation() {
    return CKObject::GetMemoryOccupation() + static_cast<int>(sizeof(CKParameterIn) - sizeof(CKObject));
}

CKBOOL CKParameterIn::IsObjectUsed(CKObject* o, CK_CLASSID cid) {
    const pg::Ref entry = Access::entry(o);
    return entry && entry == node_->source ? TRUE : CKObject::IsObjectUsed(o, cid);
}

CKERROR CKParameterIn::PrepareDependencies(CKDependenciesContext& context) {
    if (const CKERROR err = CKObject::PrepareDependencies(context); err != CK_OK)
        return err;
    return context.FinishPrepareDependencies(this, m_ClassID);
}

CKERROR CKParameterIn::RemapDependencies(CKDependenciesContext& context) {
    if (const CKERROR err = CKObject::RemapDependencies(context); err != CK_OK)
        return err;
    pg::Module& m = engine_->scripts.module;
    pg::ParamIn& node = *m.param_in_mut(id_);
    reck2::own::remap_owner(*engine_, context, node.owner, owner_);
    node.source = Access::entry(context.Remap(engine_->object(node.source)));
    pg::touch_entry(m, id_);
    return CK_OK;
}

CKERROR CKParameterIn::Copy(CKObject& o, CKDependenciesContext& context) {
    if (const CKERROR err = CKObject::Copy(o, context); err != CK_OK)
        return err;
    CKParameterIn& from = static_cast<CKParameterIn&>(o);
    const CKDWORD flags = from.GetObjectFlags() & CK_OBJECT_PARAMMASK;
    ModifyObjectFlags(flags, CK_OBJECT_PARAMMASK & ~flags);
    pg::ParamIn& node = *engine_->scripts.module.param_in_mut(id_);
    node.type = from.node_->type;
    node.owner = from.node_->owner;
    node.source = from.node_->source;
    type_ = from.type_;
    owner_ = from.owner_;
    return CK_OK;
}

CKSTRING CKParameterIn::GetClassName() {
    return const_cast<CKSTRING>("Parameter In");
}

int CKParameterIn::GetDependenciesCount(int mode) {
    return CKObject::GetDependenciesCount(mode);
}

CKSTRING CKParameterIn::GetDependencies(int i, int mode) {
    return CKObject::GetDependencies(i, mode);
}

void CKParameterIn::Register() {
    CKCLASSNOTIFYFROM(CKParameterIn, CKParameterIn);
    CKCLASSNOTIFYFROM(CKParameterIn, CKParameter);
    CKCLASSDEFAULTOPTIONS(CKParameterIn, CK_DEPENDENCIES_COPY);
}

CKParameterIn* CKParameterIn::CreateInstance(CKContext* Context) {
    return new CKParameterIn(Context);
}
