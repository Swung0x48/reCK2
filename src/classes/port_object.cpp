// The object services of CKBehaviorIO and CKBehaviorLink. They follow src/CKBehaviorIO.cpp and src/CKBehaviorLink.cpp of
// doyaGu's CK2 (https://github.com/doyaGu/CK2, Apache License 2.0), at Swung0x48/CK2 50fb908; this file stays under that
// license. Changed by reCK2: what they read and write is the program module and the records of the scripts' state.

#include "services.hpp"

namespace pg = reck2::program;
using reck2::own::Access;
using reck2::own::Engine;

// ---- CKBehaviorIO

CKStateChunk* CKBehaviorIO::Save(CKFile* file, CKDWORD flags) {
    CKStateChunk* const base = CKObject::Save(file, flags);
    if (!file && !(flags & CK_STATESAVE_BEHAVIOONLY))
        return base;
    CKStateChunk* const chunk = CreateCKStateChunk(CKCID_BEHAVIORIO, file);
    chunk->StartWrite();
    chunk->AddChunkAndDelete(base);
    chunk->WriteIdentifier(CK_STATESAVE_BEHAV_IOFLAGS);
    chunk->WriteDword(GetOldFlags());
    chunk->CloseChunk();
    return chunk;
}

CKERROR CKBehaviorIO::Load(CKStateChunk* chunk, CKFile* file) {
    if (!chunk)
        return CKERR_INVALIDPARAMETER;
    CKObject::Load(chunk, file);
    if (chunk->SeekIdentifier(CK_STATESAVE_BEHAV_IOFLAGS))
        SetOldFlags(chunk->ReadDword());
    return CK_OK;
}

// Out of its owner's list. No link of the owner or of the graph around it starts or ends here any more.
void CKBehaviorIO::PreDelete() {
    CKObject::PreDelete();
    if (!reck2::own::stays(*engine_, node_->owner))
        return;
    pg::Module& m = engine_->scripts.module;
    pg::Behavior& owner = *m.behavior_mut(node_->owner);
    reck2::own::erase(GetType() == CK_BEHAVIORIO_IN ? owner.inputs : owner.outputs, id_);
    for (const pg::Behavior* graph : {m.behavior(node_->owner), m.behavior(owner.parent)}) {
        if (!graph)
            continue;
        for (const pg::LinkId id : graph->links)
            if (pg::Link* const link = m.link_mut(id)) {
                if (link->start == id_)
                    link->start = {};
                if (link->end == id_)
                    link->end = {};
            }
    }
    m.touch(node_->owner);
    engine_->level(node_->owner);
}

int CKBehaviorIO::GetMemoryOccupation() {
    return CKObject::GetMemoryOccupation() + static_cast<int>(sizeof(CKBehaviorIO) - sizeof(CKObject));
}

CKERROR CKBehaviorIO::RemapDependencies(CKDependenciesContext& context) {
    if (const CKERROR err = CKObject::RemapDependencies(context); err != CK_OK)
        return err;
    pg::Module& m = engine_->scripts.module;
    reck2::own::remap(*engine_, context, m.io_mut(id_)->owner);
    m.touch(node_->owner);
    return CK_OK;
}

// The links that start here list themselves when they are remapped.
CKERROR CKBehaviorIO::Copy(CKObject& o, CKDependenciesContext& context) {
    if (const CKERROR err = CKObject::Copy(o, context); err != CK_OK)
        return err;
    CKBehaviorIO& from = static_cast<CKBehaviorIO&>(o);
    const CKDWORD flags = from.GetObjectFlags() & CK_OBJECT_IOMASK;
    ModifyObjectFlags(flags, CK_OBJECT_IOMASK & ~flags);
    engine_->scripts.module.io_mut(id_)->owner = from.node_->owner;
    return CK_OK;
}

CKSTRING CKBehaviorIO::GetClassName() {
    return const_cast<CKSTRING>("Behavior IO");
}

int CKBehaviorIO::GetDependenciesCount(int mode) {
    return CKObject::GetDependenciesCount(mode);
}

CKSTRING CKBehaviorIO::GetDependencies(int i, int mode) {
    return CKObject::GetDependencies(i, mode);
}

void CKBehaviorIO::Register() {
    CKCLASSNOTIFYFROM(CKBehaviorIO, CKBehavior);
    CKCLASSDEFAULTOPTIONS(CKBehaviorIO, CK_DEPENDENCIES_COPY);
}

CKBehaviorIO* CKBehaviorIO::CreateInstance(CKContext* Context) {
    return new CKBehaviorIO(Context);
}

// ---- CKBehaviorLink

namespace {

// The link is among those that leave its start, once.
void join_start(pg::Module& m, pg::LinkId id) {
    pg::Io* const start = m.io_mut(m.link(id)->start);
    if (!start || reck2::own::lists(start->links, id))
        return;
    start->links.push_back(id);
    m.touch(start->owner);
}

}  // namespace

CKStateChunk* CKBehaviorLink::Save(CKFile* file, CKDWORD flags) {
    CKStateChunk* const base = CKObject::Save(file, flags);
    if (!file && !(flags & CK_STATESAVE_BEHAV_LINKONLY))
        return base;
    CKStateChunk* const chunk = CreateCKStateChunk(CKCID_BEHAVIORLINK, file);
    chunk->StartWrite();
    chunk->AddChunkAndDelete(base);
    chunk->WriteIdentifier(CK_STATESAVE_BEHAV_LINK_NEWDATA);
    WakeScript();
    chunk->WriteDword(static_cast<CKWORD>(state_->left) |
                      static_cast<CKDWORD>(static_cast<CKWORD>(node_->initial_delay)) << 16);
    chunk->WriteObject(GetInBehaviorIO());
    chunk->WriteObject(GetOutBehaviorIO());
    chunk->CloseChunk();
    return chunk;
}

// The link leaves the list of its start, and PostLoad lists it at the one it has then. Without a file nobody calls
// PostLoad, and the link stays out: so in CK.
CKERROR CKBehaviorLink::Load(CKStateChunk* chunk, CKFile* file) {
    if (!chunk)
        return CKERR_INVALIDPARAMETER;
    CKObject::Load(chunk, file);
    pg::Link next = *node_;
    const auto read_ends = [&] {
        reck2::own::read(*engine_, m_Context, *chunk, next.start);
        reck2::own::read(*engine_, m_Context, *chunk, next.end);
    };
    if (chunk->SeekIdentifier(CK_STATESAVE_BEHAV_LINK_NEWDATA)) {
        const CKDWORD delays = chunk->ReadDword();
        engine_->scripts.nodes.write(id_)->down->left = static_cast<std::int16_t>(delays);
        next.initial_delay = static_cast<std::int16_t>(delays >> 16);
        read_ends();
    } else {  // the first files
        if (chunk->SeekIdentifier(CK_STATESAVE_BEHAV_LINK_CURDELAY))
            engine_->scripts.nodes.write(id_)->down->left = static_cast<std::int16_t>(chunk->ReadInt());
        if (chunk->SeekIdentifier(CK_STATESAVE_BEHAV_LINK_IOS))
            read_ends();
        if (chunk->SeekIdentifier(CK_STATESAVE_BEHAV_LINK_DELAY))
            next.initial_delay = static_cast<std::int16_t>(chunk->ReadInt());
    }
    pg::Module& m = engine_->scripts.module;
    pg::Batch batch(m);
    if (pg::Io* const start = m.io_mut(node_->start); start && reck2::own::erase(start->links, id_))
        m.touch(start->owner);
    if (next == *node_)
        return CK_OK;
    *m.link_mut(id_) = std::move(next);
    pg::touch_entry(m, id_);
    return CK_OK;
}

void CKBehaviorLink::PostLoad() {
    join_start(engine_->scripts.module, id_);
    CKObject::PostLoad();
}

// Out of its start's list, and out of the links of the start's owner. A link that starts at a port of a child stays in
// the list of its graph, as in CK, where it finds no link.
void CKBehaviorLink::PreDelete() {
    CKObject::PreDelete();
    pg::Module& m = engine_->scripts.module;
    pg::Io* const start = m.io_mut(node_->start);
    if (!start)
        return;
    if (reck2::own::stays(*engine_, node_->start))
        reck2::own::erase(start->links, id_);
    if (!reck2::own::stays(*engine_, start->owner))
        return;
    m.touch(start->owner);
    if (reck2::own::erase(m.behavior_mut(start->owner)->links, id_))
        engine_->level(start->owner);
}

int CKBehaviorLink::GetMemoryOccupation() {
    return CKObject::GetMemoryOccupation() + static_cast<int>(sizeof(CKBehaviorLink) - sizeof(CKObject));
}

CKBOOL CKBehaviorLink::IsObjectUsed(CKObject* obj, CK_CLASSID cid) {
    const pg::Ref entry = Access::entry(obj);
    return entry && (entry == node_->start || entry == node_->end) ? TRUE : CKObject::IsObjectUsed(obj, cid);
}

CKERROR CKBehaviorLink::RemapDependencies(CKDependenciesContext& context) {
    if (const CKERROR err = CKObject::RemapDependencies(context); err != CK_OK)
        return err;
    pg::Module& m = engine_->scripts.module;
    pg::Link& link = *m.link_mut(id_);
    reck2::own::remap(*engine_, context, link.start);
    reck2::own::remap(*engine_, context, link.end);
    join_start(m, id_);
    return CK_OK;
}

CKERROR CKBehaviorLink::Copy(CKObject& o, CKDependenciesContext& context) {
    if (const CKERROR err = CKObject::Copy(o, context); err != CK_OK)
        return err;
    const CKBehaviorLink& from = static_cast<CKBehaviorLink&>(o);
    pg::Link& link = *engine_->scripts.module.link_mut(id_);
    link.start = from.node_->start;
    link.end = from.node_->end;
    link.initial_delay = from.node_->initial_delay;
    from.WakeScript();
    reck2::own::Arc* const arc = engine_->scripts.nodes.write(id_);
    arc->down->left = from.state_->left;
    arc->wait(from.state_->waiting != 0);
    return CK_OK;
}

CKSTRING CKBehaviorLink::GetClassName() {
    return const_cast<CKSTRING>("Behavior Link");
}

int CKBehaviorLink::GetDependenciesCount(int mode) {
    return CKObject::GetDependenciesCount(mode);
}

CKSTRING CKBehaviorLink::GetDependencies(int i, int mode) {
    return CKObject::GetDependencies(i, mode);
}

void CKBehaviorLink::Register() {
    CKCLASSNOTIFYFROM(CKBehaviorLink, CKBehaviorIO);
    CKCLASSDEFAULTOPTIONS(CKBehaviorLink, CK_DEPENDENCIES_COPY);
}

CKBehaviorLink* CKBehaviorLink::CreateInstance(CKContext* Context) {
    return new CKBehaviorLink(Context);
}
