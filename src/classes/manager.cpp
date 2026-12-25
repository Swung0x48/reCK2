// CKBehaviorManager: the lists of objects. The frame loop is in frame.cpp.

#include "access.hpp"

using reck2::own::Access;

extern CKPluginEntry* g_TheCurrentPluginEntry;  // CKPluginManager.cpp: whose init function runs

CKBehaviorManager::CKBehaviorManager(CKContext* Context)
    : CKBaseManager(Context, BEHAVIOR_MANAGER_GUID, "Behavior Manager"),
      m_CurrentBehavior(nullptr),
      m_BehaviorMaxIteration(8000),
      engine_(new reck2::own::Engine) {
    m_Context->RegisterNewManager(this);
}

CKBehaviorManager::~CKBehaviorManager() {
    delete engine_;
}

void CKBehaviorManager::TakeScripts(const reck2::lean::native::Library& library) {
    const CKPluginDll* const dll =
        g_TheCurrentPluginEntry ? CKGetPluginManager()->GetPluginDllInfo(g_TheCurrentPluginEntry->m_PluginDllIndex) : nullptr;
    engine_->libraries.push_back({&library, dll ? dll->m_DllFileName.CStr() : ""});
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
}

int CKBehaviorManager::RemoveAllObjects() {
    m_BeObjects.Clear();
    m_BeObjectNextFrame.Clear();
    m_Behaviors.Clear();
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

// Around everything a file brings (CKFile::LoadFileData), also when it cannot be read.
CKERROR CKBehaviorManager::PreLoad() {
    engine_->file.emplace(engine_->scripts.nodes);
    return CK_OK;
}

CKERROR CKBehaviorManager::PostLoad() {
    engine_->file.reset();
    return CK_OK;
}
