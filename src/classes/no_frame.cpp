// The members that run scripts. The frame loop is not built yet: each says so through its context and does nothing. This
// file goes with the last of them.

#include "CKAll.h"

namespace {

void not_built(CKContext* context, const char* member) {
    context->OutputToConsoleEx(const_cast<CKSTRING>("%s : the frame loop is not built"), member);
}

}  // namespace

int CKBehavior::Execute(float) {
    not_built(m_Context, "CKBehavior::Execute");
    return CKBR_OK;
}

CKERROR CKBehaviorManager::Execute(float) {
    not_built(m_Context, "CKBehaviorManager::Execute");
    return CK_OK;
}

CKERROR CKBehaviorManager::ExecuteDebugStart(float) {
    not_built(m_Context, "CKBehaviorManager::ExecuteDebugStart");
    return CK_OK;
}

void CKBehaviorManager::ManageObjectsActivity() {
    not_built(m_Context, "CKBehaviorManager::ManageObjectsActivity");
}

CKERROR CKBehaviorManager::PreProcess() {
    not_built(m_Context, "CKBehaviorManager::PreProcess");
    return CK_OK;
}

void CKDebugContext::Init(XObjectPointerArray&, float) {
    not_built(m_Context, "CKDebugContext::Init");
}

void CKDebugContext::StepInto(CKBehavior*) {
    not_built(m_Context, "CKDebugContext::StepInto");
}

void CKDebugContext::StepBehavior() {
    not_built(m_Context, "CKDebugContext::StepBehavior");
}

CKBOOL CKDebugContext::DebugStep() {
    not_built(m_Context, "CKDebugContext::DebugStep");
    return FALSE;
}
