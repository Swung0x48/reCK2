// CKBehaviorIO and CKBehaviorLink.

#include "services.hpp"

namespace pg = reck2::program;
namespace of = reck2::program::object_flags;
using reck2::own::Access;
using reck2::own::object;

CK_CLASSID CKBehaviorIO::m_ClassID = CKCID_BEHAVIORIO;
CK_CLASSID CKBehaviorLink::m_ClassID = CKCID_BEHAVIORLINK;

CKBehaviorIO::CKBehaviorIO(CKContext* Context, CKSTRING name)
    : CKObject(Context, name), engine_(&Access::engine(Context)) {
    pg::Module& m = engine_->scripts.module;
    id_ = m.as_io(engine_->take(pg::Kind::Io));
    if (!id_)
        id_ = m.new_io(reck2::own::view(name));
    node_ = m.io(id_);
    engine_->hold(id_, *this);
}

CKBehaviorIO::~CKBehaviorIO() {
    engine_->release(id_, *this);
}

CK_CLASSID CKBehaviorIO::GetClassID() {
    return m_ClassID;
}

void CKBehaviorIO::SetType(int Type) {
    ModifyObjectFlags(static_cast<CKDWORD>(Type), CK_OBJECT_IOTYPEMASK & ~static_cast<CKDWORD>(Type));
}

int CKBehaviorIO::GetType() {
    return static_cast<int>(node_->object_flags & of::IoTypeMask);
}

CKBehavior* CKBehaviorIO::GetOwner() {
    return object<CKBehavior>(*engine_, node_->owner);
}

void CKBehaviorIO::SetOwner(CKBehavior* b) {
    pg::set_io_owner(engine_->scripts.module, id_, Access::id(b));
}

int CKBehaviorIO::GetLinkCount() {
    return static_cast<int>(node_->links.size());
}

CKBehaviorLink* CKBehaviorIO::GetLink(int pos) {
    const auto i = static_cast<std::size_t>(pos);
    return i < node_->links.size() ? object<CKBehaviorLink>(*engine_, node_->links[i]) : nullptr;
}

CKERROR CKBehaviorIO::MoveLink(int src, int dst) {
    return pg::move_io_link(engine_->scripts.module, id_, static_cast<std::size_t>(src), static_cast<std::size_t>(dst))
               ? CK_OK
               : CKERR_INVALIDPARAMETER;
}

void CKBehaviorIO::CheckPreDeletion() {
    if (!node_->owner || reck2::own::stays(*engine_, node_->owner))
        return;
    engine_->scripts.module.touch(node_->owner);
    engine_->scripts.module.io_mut(id_)->owner = {};
}

void CKBehaviorIO::Activate(CKBOOL Active) {
    if (!(node_->object_flags & of::IoOut))
        engine_->sleepers.wake(node_->owner);
    else if (CKBehavior* const owner = GetOwner())
        Access::before_output(*owner);
    engine_->scripts.nodes.write(id_)->set(Active != FALSE);
}

CKDWORD CKBehaviorIO::GetObjectFlags() {
    return CKObject::GetObjectFlags() | (node_->object_flags & of::IoTypeMask) | *state_;
}

void CKBehaviorIO::ModifyObjectFlags(CKDWORD add, CKDWORD remove) {
    const CKDWORD flags = (GetObjectFlags() | add) & ~remove;
    pg::set_object_flags(engine_->scripts.module, id_, of::IoTypeMask, flags);
    if (const std::uint32_t open = flags & reck2::own::PortActive; open != *state_) {
        // One that is in no list, as while a file is loaded, is no script's: the edit that puts it into one says so.
        if (node_->owner || !engine_->scripts.nodes.alone(id_))
            engine_->touched(node_->owner);
        engine_->scripts.nodes.write(id_)->set(open != 0);
    }
    const CKDWORD mine = flags & ~(of::IoTypeMask | of::IoActive);
    CKObject::ModifyObjectFlags(mine, ~mine);
}

// The flags of files before version 2: 1 input, 2 output, 0x100 active.
void CKBehaviorIO::SetOldFlags(CKDWORD flags) {
    CKDWORD mine = 0;
    if (flags & 0x01) mine |= CK_BEHAVIORIO_IN;
    if (flags & 0x02) mine |= CK_BEHAVIORIO_OUT;
    if (flags & 0x100) mine |= CK_BEHAVIORIO_ACTIVE;
    ModifyObjectFlags(mine, CK_OBJECT_IOMASK & ~mine);
}

CKDWORD CKBehaviorIO::GetOldFlags() {
    const CKDWORD flags = GetObjectFlags();
    return (flags & CK_BEHAVIORIO_IN ? 0x01 : 0) | (flags & CK_BEHAVIORIO_OUT ? 0x02 : 0) |
           (flags & CK_BEHAVIORIO_ACTIVE ? 0x100 : 0);
}

CKBehaviorLink::CKBehaviorLink(CKContext* Context, CKSTRING name)
    : CKObject(Context, name), engine_(&Access::engine(Context)) {
    pg::Module& m = engine_->scripts.module;
    id_ = m.as_link(engine_->take(pg::Kind::Link));
    if (!id_)
        id_ = m.new_link();
    node_ = m.link(id_);
    engine_->hold(id_, *this);
}

CKBehaviorLink::~CKBehaviorLink() {
    engine_->release(id_, *this);
}

CK_CLASSID CKBehaviorLink::GetClassID() {
    return m_ClassID;
}

CKERROR CKBehaviorLink::SetInBehaviorIO(CKBehaviorIO* ckbioin) {
    return pg::set_link_start(engine_->scripts.module, id_, Access::id(ckbioin)) ? CK_OK : CKERR_INVALIDPARAMETER;
}

CKERROR CKBehaviorLink::SetOutBehaviorIO(CKBehaviorIO* ckbioout) {
    return pg::set_link_end(engine_->scripts.module, id_, Access::id(ckbioout)) ? CK_OK : CKERR_INVALIDPARAMETER;
}

CKBehaviorIO* CKBehaviorLink::GetInBehaviorIO() {
    return object<CKBehaviorIO>(*engine_, node_->start);
}

CKBehaviorIO* CKBehaviorLink::GetOutBehaviorIO() {
    return object<CKBehaviorIO>(*engine_, node_->end);
}

// Its countdown is behind while its script sleeps.
void CKBehaviorLink::WakeScript() const {
    if (const pg::Io* const start = engine_->scripts.module.io(node_->start))
        engine_->sleepers.wake(start->owner);
}

int CKBehaviorLink::GetActivationDelay() {
    WakeScript();
    return state_->left;
}

void CKBehaviorLink::SetActivationDelay(int delay) {
    WakeScript();
    engine_->scripts.nodes.write(id_)->down->left = static_cast<std::int16_t>(delay);
}

void CKBehaviorLink::ResetActivationDelay() {
    WakeScript();
    engine_->scripts.nodes.write(id_)->down->left = node_->initial_delay;
}

// One taken out of its graph while it is counted down keeps its countdown, and nobody counts it.
CKBOOL CKBehaviorLink::IsActivationPending() {
    return state_->waiting && !engine_->scripts.nodes.alone(id_) ? TRUE : FALSE;
}

void CKBehaviorLink::SetInitialActivationDelay(int delay) {
    pg::set_link_delay(engine_->scripts.module, id_, delay);
}

int CKBehaviorLink::GetInitialActivationDelay() {
    return node_->initial_delay;
}

void CKBehaviorLink::CheckPreDeletion() {
    pg::Module& m = engine_->scripts.module;
    for (pg::IoId pg::Link::* const end : {&pg::Link::start, &pg::Link::end})
        if (node_->*end && !reck2::own::stays(*engine_, node_->*end)) {
            pg::touch_entry(m, id_);
            m.link_mut(id_)->*end = {};
        }
}

CKDWORD CKBehaviorLink::GetFlags() {
    return GetObjectFlags() & CK_OBJECT_BEHAVIORLINKMASK;
}

void CKBehaviorLink::SetFlags(CKDWORD flags) {
    ModifyObjectFlags(flags, CK_OBJECT_BEHAVIORLINKMASK & ~flags);
}

// "Reserved" is the program's. Nothing in CK2 or a block writes "activated last frame"; it stays in CKObject's word.
CKDWORD CKBehaviorLink::GetObjectFlags() {
    return CKObject::GetObjectFlags() | (node_->object_flags & of::LinkReserved);
}

void CKBehaviorLink::ModifyObjectFlags(CKDWORD add, CKDWORD remove) {
    const CKDWORD flags = (GetObjectFlags() | add) & ~remove;
    pg::set_object_flags(engine_->scripts.module, id_, of::LinkReserved, flags);
    const CKDWORD mine = flags & ~of::LinkReserved;
    CKObject::ModifyObjectFlags(mine, ~mine);
}
