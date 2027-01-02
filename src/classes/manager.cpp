// CKBehaviorManager: the lists of objects. The frame loop is in frame.cpp.

#include "access.hpp"

#include <cstddef>

#ifdef RECK2_ENGINE_RUNTIME
#include "../blocks/runtime.hpp"
#endif

using reck2::own::Access;

CKBehaviorManager::CKBehaviorManager(CKContext* Context)
    : CKBaseManager(Context, BEHAVIOR_MANAGER_GUID, "Behavior Manager"),
      m_CurrentBehavior(nullptr),
      m_BehaviorMaxIteration(8000),
      engine_(new reck2::own::Engine) {
    m_Context->RegisterNewManager(this);
#ifdef RECK2_ENGINE_RUNTIME
    reck2::blocks::register_runtime(*m_Context);
#endif
}

CKBehaviorManager::~CKBehaviorManager() {
    delete engine_;
}

int CKBehaviorManager::GetObjectsCount() {
    return m_BeObjects.Size();
}

CKBeObject* CKBehaviorManager::GetObject(int pos) {
    return pos >= 0 && pos < m_BeObjects.Size() ? static_cast<CKBeObject*>(m_BeObjects[pos]) : nullptr;
}

CKERROR CKBehaviorManager::AddObject(CKBeObject* beo) {
    if (!beo)
        return CKERR_INVALIDPARAMETER;
    if (m_BeObjects.AddIfNotHere(beo))
        SortObjects();
    return CK_OK;
}

void CKBehaviorManager::SortObjects() {
    m_BeObjects.Sort(CKBeObject::BeObjectPrioritySort);
    engine_->sleepers.order_changed();
}

int CKBehaviorManager::RemoveAllObjects() {
    m_BeObjects.Clear();
    m_BeObjectNextFrame.Clear();
    m_Behaviors.Clear();
    engine_->sleepers.order_changed();
    return 0;
}

int CKBehaviorManager::GetBehaviorMaxIteration() {
    return m_BehaviorMaxIteration;
}

void CKBehaviorManager::SetBehaviorMaxIteration(int n) {
    m_BehaviorMaxIteration = n;
}

namespace {

// Next frame's list counts what was asked for an object, additions less removals.
CKERROR count(BeObjectTable& table, CKBeObject* beo, int change) {
    if (!beo)
        return CKERR_INVALIDOBJECT;
    if (!table.Insert(beo->GetID(), change, FALSE))
        if (int* const n = table.FindPtr(beo->GetID()))
            *n += change;
    return CK_OK;
}

}  // namespace

int CKBehaviorManager::AddObjectNextFrame(CKBeObject* beo) {
    return count(m_BeObjectNextFrame, beo, 1);
}

int CKBehaviorManager::RemoveObjectNextFrame(CKBeObject* beo) {
    return count(m_BeObjectNextFrame, beo, -1);
}

void CKBehaviorManager::MessageCame(CKBeObject* to) {
    for (int i = 0; i < to->GetScriptCount(); ++i)
        engine_->sleepers.wake_for_message(Access::id(to->GetScript(i)));
}

// Called by CK's sources (sdk/patches/0129 to 0132).
void CKObjectsChanged(CKContext* context, CK_ID id) {
    auto& engine = Access::engine(context);
    ++engine.objects_changed;
    engine.objects_altered.set(id);
}

void CKAttributesChanged(CKContext* context) {
    ++Access::engine(context).attributes_changed;
}

void CKScriptsChanged(CKContext* context) {
    ++Access::engine(context).scripts_changed;
}

void CKMessageNamesChanged(CKContext* context) {
    ++Access::engine(context).message_names_changed;
}

void CKColumnsChanged(CKContext* context) {
    ++Access::engine(context).columns_changed;
}

void CKScenesChanged(CKContext* context) {
    ++Access::engine(context).scenes_changed;
}

void CKGroupsChanged(CKContext* context) {
    ++Access::engine(context).groups_changed;
}

reck2::state::Heap& CKWorldMemory(CKContext* context) {
    return Access::engine(context).world;
}

reck2::state::ById<reck2::state::ObjectState>& CKWorldObjectStates(CKContext* context) {
    return Access::engine(context).object_states;
}

void CKObjectFlagsWritten(CKContext* context, CK_ID id) {
    Access::engine(context).flags_written.set(id);
}

#ifdef RECK2_ENGINE_RUNTIME  // CK2's headers without the patches do not have it
CKObject& CKObjectFlagWord::Object() const {
    const auto* const at = reinterpret_cast<const char*>(this) - offsetof(CKObject, m_ObjectFlags);
    return *const_cast<CKObject*>(reinterpret_cast<const CKObject*>(at));
}

// Calls f with the object as the class whose GetObjectFlags and ModifyObjectFlags know all of its bits.
template <typename F>
static auto with_all_flags(CKObject& o, const F& f) {
    switch (o.GetClassID()) {
    case CKCID_BEHAVIORIO: return f(static_cast<CKBehaviorIO&>(o));
    case CKCID_BEHAVIORLINK: return f(static_cast<CKBehaviorLink&>(o));
    case CKCID_PARAMETERIN: return f(static_cast<CKParameterIn&>(o));
    case CKCID_PARAMETER:
    case CKCID_PARAMETEROUT:
    case CKCID_PARAMETERLOCAL: return f(static_cast<CKParameter&>(o));
    default: return f(o);
    }
}

CKDWORD CKObjectFlagWord::Get() const {
    return with_all_flags(Object(), [](auto& o) { return o.GetObjectFlags(); });
}

void CKObjectFlagWord::Set(CKDWORD flags) {
    with_all_flags(Object(), [&](auto& o) { o.ModifyObjectFlags(flags, ~flags); });
}

CKDWORD* CKObjectFlagWord::Lend() {
    if (CKContext* const context = Object().m_Context)
        CKObjectFlagsWritten(context, Object().m_ID);
    return &m_Word;
}
#endif

CKERROR CKBehaviorManager::PreLoad() {
    return CK_OK;
}

CKERROR CKBehaviorManager::PostLoad() {
    engine_->sleepers.order_changed();  // a file's scripts say for themselves what they are, objects in the list too
    return CK_OK;
}
