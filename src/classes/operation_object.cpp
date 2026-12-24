// The object services of CKParameterOperation. They follow src/CKParameterOperation.cpp of doyaGu's CK2
// (https://github.com/doyaGu/CK2, Apache License 2.0), at Swung0x48/CK2 50fb908; this file stays under that licence.
// Changed by reCK2: what they read and write is the program module.

#include <utility>

#include "services.hpp"

namespace pg = reck2::program;
using reck2::own::Access;
using reck2::own::guid;

void CKParameterOperation::PreSave(CKFile* file, CKDWORD flags) {
    CKObject::PreSave(file, flags);
    file->SaveObject(GetOutParameter(), flags);
    file->SaveObject(GetInParameter1(), flags);
    file->SaveObject(GetInParameter2(), flags);
}

CKStateChunk* CKParameterOperation::Save(CKFile* file, CKDWORD flags) {
    CKStateChunk* const base = CKObject::Save(file, flags);
    CKStateChunk* const chunk = CreateCKStateChunk(CKCID_PARAMETEROPERATION, file);
    chunk->StartWrite();
    chunk->AddChunkAndDelete(base);
    if (file) {
        chunk->WriteIdentifier(CK_STATESAVE_OPERATIONNEWDATA);
        chunk->WriteGuid(GetOperationGuid());
        chunk->StartObjectIDSequence(3);
        chunk->WriteObjectSequence(GetInParameter1());
        chunk->WriteObjectSequence(GetInParameter2());
        chunk->WriteObjectSequence(GetOutParameter());
        chunk->CloseChunk();
        return chunk;
    }

    // Without a file its parameters are in it. All are saved before the first is written.
    const auto write = [&](CKDWORD identifier, std::initializer_list<CKObject*> parameters) {
        std::vector<std::pair<CKObject*, CKStateChunk*>> saved;
        chunk->WriteIdentifier(identifier);
        for (CKObject* const p : parameters)
            saved.emplace_back(p, p ? p->Save(nullptr, 0xFFFF) : nullptr);
        for (const auto& [p, state] : saved) {
            chunk->WriteObject(p);
            chunk->WriteSubChunk(state);
            delete state;
        }
    };
    if (flags & CK_STATESAVE_OPERATIONOP) {
        chunk->WriteIdentifier(CK_STATESAVE_OPERATIONOP);
        chunk->WriteGuid(GetOperationGuid());
    }
    if (flags & CK_STATESAVE_OPERATIONDEFAULTDATA) {
        chunk->WriteIdentifier(CK_STATESAVE_OPERATIONDEFAULTDATA);
        chunk->WriteObject(GetOwner());
    }
    if (flags & CK_STATESAVE_OPERATIONINPUTS)
        write(CK_STATESAVE_OPERATIONINPUTS, {GetInParameter1(), GetInParameter2()});
    if (flags & CK_STATESAVE_OPERATIONOUTPUT)
        write(CK_STATESAVE_OPERATIONOUTPUT, {GetOutParameter()});
    chunk->CloseChunk();
    return chunk;
}

CKERROR CKParameterOperation::Load(CKStateChunk* chunk, CKFile* file) {
    if (!chunk)
        return CKERR_INVALIDPARAMETER;
    CKObject::Load(chunk, file);
    pg::Operation next = *node_;
    const auto read = [&](auto& id) { reck2::own::read(*engine_, m_Context, *chunk, id); };
    // A parameter; without a file its own chunk follows.
    const auto read_parameter = [&](auto& id) {
        read(id);
        if (file)
            return;
        CKStateChunk* const saved = chunk->ReadSubChunk();
        CKObject* const p = engine_->object(id);
        if (p && saved)
            p->Load(saved, nullptr);
        delete saved;
    };
    if (file && chunk->SeekIdentifier(CK_STATESAVE_OPERATIONNEWDATA)) {
        next.operation = guid(chunk->ReadGuid());
        chunk->StartReadSequence();
        if (chunk->GetDataVersion() < 5)
            chunk->ReadObject(m_Context);  // the owner
        read(next.in1);
        read(next.in2);
        read(next.out);
    } else {
        if (chunk->SeekIdentifier(CK_STATESAVE_OPERATIONOP))
            next.operation = guid(chunk->ReadGuid());
        if (chunk->SeekIdentifier(CK_STATESAVE_OPERATIONDEFAULTDATA))
            read(next.owner);
        if (chunk->SeekIdentifier(CK_STATESAVE_OPERATIONOUTPUT))
            read_parameter(next.out);
        if (chunk->SeekIdentifier(CK_STATESAVE_OPERATIONINPUTS)) {
            read_parameter(next.in1);
            read_parameter(next.in2);
        }
    }
    if (next != *node_) {
        pg::Module& m = engine_->scripts.module;
        pg::Batch batch(m);
        m.touch(node_->owner);
        *m.operation_mut(id_) = std::move(next);
        m.touch(node_->owner);
    }
    if (!file)
        Update();
    return CK_OK;
}

void CKParameterOperation::PostLoad() {
    CKObject::PostLoad();
}

void CKParameterOperation::PreDelete() {
    CKObject::PreDelete();
    pg::Module& m = engine_->scripts.module;
    if (reck2::own::stays(*engine_, node_->owner) &&
        reck2::own::erase(m.behavior_mut(node_->owner)->operations, id_))
        m.touch(node_->owner);
}

int CKParameterOperation::GetMemoryOccupation() {
    return CKObject::GetMemoryOccupation() + static_cast<int>(sizeof(CKParameterOperation) - sizeof(CKObject));
}

CKBOOL CKParameterOperation::IsObjectUsed(CKObject* o, CK_CLASSID cid) {
    const pg::Ref entry = Access::entry(o);
    return entry && (entry == node_->in1 || entry == node_->in2 || entry == node_->out) ? TRUE
                                                                                        : CKObject::IsObjectUsed(o, cid);
}

CKERROR CKParameterOperation::PrepareDependencies(CKDependenciesContext& context) {
    if (const CKERROR err = CKObject::PrepareDependencies(context); err != CK_OK)
        return err;
    for (CKObject* const p : {static_cast<CKObject*>(GetInParameter1()), static_cast<CKObject*>(GetInParameter2()),
                              static_cast<CKObject*>(GetOutParameter())})
        if (p)
            p->PrepareDependencies(context);
    return context.FinishPrepareDependencies(this, m_ClassID);
}

CKERROR CKParameterOperation::RemapDependencies(CKDependenciesContext& context) {
    if (const CKERROR err = CKObject::RemapDependencies(context); err != CK_OK)
        return err;
    pg::Module& m = engine_->scripts.module;
    pg::Operation& node = *m.operation_mut(id_);
    reck2::own::remap(*engine_, context, node.in1);
    reck2::own::remap(*engine_, context, node.in2);
    reck2::own::remap(*engine_, context, node.out);
    reck2::own::remap(*engine_, context, node.owner);
    m.touch(node.owner);
    Update();
    return CK_OK;
}

CKERROR CKParameterOperation::Copy(CKObject& o, CKDependenciesContext& context) {
    if (const CKERROR err = CKObject::Copy(o, context); err != CK_OK)
        return err;
    const CKParameterOperation& from = static_cast<CKParameterOperation&>(o);
    pg::Operation& node = *engine_->scripts.module.operation_mut(id_);
    node.operation = from.node_->operation;
    node.in1 = from.node_->in1;
    node.in2 = from.node_->in2;
    node.out = from.node_->out;
    node.owner = from.node_->owner;
    function_ = from.function_;
    swapped_ = from.swapped_;
    return CK_OK;
}

CKSTRING CKParameterOperation::GetClassName() {
    return const_cast<CKSTRING>("Parameter Operation");
}

int CKParameterOperation::GetDependenciesCount(int mode) {
    return CKObject::GetDependenciesCount(mode);
}

CKSTRING CKParameterOperation::GetDependencies(int i, int mode) {
    return CKObject::GetDependencies(i, mode);
}

void CKParameterOperation::Register() {
    CKCLASSDEFAULTOPTIONS(CKParameterOperation, CK_DEPENDENCIES_COPY);
}

CKParameterOperation* CKParameterOperation::CreateInstance(CKContext* Context) {
    return new CKParameterOperation(Context);
}
