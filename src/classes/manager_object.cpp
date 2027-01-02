// CKBehaviorManager and CKDebugContext: what they do when objects come and go and a context is played, paused, saved and
// loaded. They follow src/CKBehaviorManager.cpp and src/CKDebugContext.cpp of doyaGu's CK2
// (https://github.com/doyaGu/CK2, Apache License 2.0), at Swung0x48/CK2 50fb908; this file stays under that license.

#include "access.hpp"

namespace {

constexpr CKDWORD MaxIterationSaved = 0x58D621AE;
constexpr int MaxIteration = 8000;  // the one that is not saved

}  // namespace

CKStateChunk* CKBehaviorManager::SaveData(CKFile* SavedFile) {
    if (m_BehaviorMaxIteration == MaxIteration)
        return nullptr;
    CKStateChunk* const chunk = CreateCKStateChunk(0, SavedFile);
    chunk->StartWrite();
    chunk->WriteIdentifier(MaxIterationSaved);
    chunk->WriteInt(m_BehaviorMaxIteration);
    chunk->CloseChunk();
    return chunk;
}

CKERROR CKBehaviorManager::LoadData(CKStateChunk* chunk, CKFile*) {
    if (!chunk) {
        m_BehaviorMaxIteration = MaxIteration;
        return CKERR_INVALIDPARAMETER;
    }
    chunk->StartRead();
    chunk->SeekIdentifier(MaxIterationSaved);
    m_BehaviorMaxIteration = chunk->ReadInt();
    return CK_OK;
}

CKERROR CKBehaviorManager::OnCKPlay() {
    m_Context->WarnAllBehaviors(CKM_BEHAVIORRESUME);
    return CK_OK;
}

CKERROR CKBehaviorManager::OnCKPause() {
    m_Context->WarnAllBehaviors(CKM_BEHAVIORPAUSE);
    return CK_OK;
}

CKERROR CKBehaviorManager::PreClearAll() {
    // CKCloseContext calls ClearAll before deleting objects and managers.
    // Leave any externally supplied runner with its owner.
    if (engine_->generation) ++*engine_->generation;
    engine_->interpreter.reset();
    RemoveAllObjects();
    return CK_OK;
}

CKERROR CKBehaviorManager::SequenceToBeDeleted(CK_ID*, int) {
    const int before = m_BeObjects.Size();
    m_BeObjects.Check();
    if (m_BeObjects.Size() != before)
        engine_->sleepers.order_changed();
    m_Behaviors.Check();
    return CK_OK;
}

CKERROR CKBehaviorManager::SequenceDeleted(CK_ID*, int) {
    for (BeObjectTableIt it = m_BeObjectNextFrame.Begin(); it != m_BeObjectNextFrame.End();) {
        if (m_Context->GetObject(it.GetKey()))
            ++it;
        else
            it = m_BeObjectNextFrame.Remove(it);
    }
    return CK_OK;
}

// No code is linked to the cells of an array yet.
void CKBehaviorManager::ArrayReshaped(CKDataArray*) {
    ++engine_->arrays_reshaped;
}

void CKDebugContext::Clear() {
    CurrentObject = nullptr;
    CurrentScript = nullptr;
    CurrentBehavior = nullptr;
    SubBehavior = nullptr;
    ObjectsToExecute.Clear();
    ScriptsToExecute.Clear();
    BehaviorStack.Clear();
    InDebug = FALSE;
}
