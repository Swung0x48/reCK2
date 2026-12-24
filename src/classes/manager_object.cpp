// CKBehaviorManager and CKDebugContext: what they do when objects come and go and a context is played, paused, saved and
// loaded. They follow src/CKBehaviorManager.cpp and src/CKDebugContext.cpp of doyaGu's CK2
// (https://github.com/doyaGu/CK2, Apache License 2.0), at Swung0x48/CK2 18ad761; this file stays under that licence.

#include "CKAll.h"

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

// CK forgets here which behaviors ran in the last frame; reCK2 keeps no such marks.
CKERROR CKBehaviorManager::PreProcess() {
    return CK_OK;
}

CKERROR CKBehaviorManager::PreClearAll() {
    RemoveAllObjects();
    return CK_OK;
}

CKERROR CKBehaviorManager::SequenceToBeDeleted(CK_ID*, int) {
    m_BeObjects.Check();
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
void CKBehaviorManager::ArrayReshaped(CKDataArray*) {}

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
