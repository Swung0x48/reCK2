// The members that run a frame in single steps. They are not built: each says so through its context and does nothing,
// and the first one refuses the frame. Only CKContext::ProcessDebugStart and ProcessDebugStep lead here, for an editor
// or a host that prints a frame step by step; a game never calls them. They can be built when somebody wants them.

#include "CKAll.h"

namespace {

void not_built(CKContext* context, const char* member) {
    context->OutputToConsoleEx(const_cast<CKSTRING>("%s : single stepping is not built"), member);
}

}  // namespace

CKERROR CKBehaviorManager::ExecuteDebugStart(float) {
    not_built(m_Context, "CKBehaviorManager::ExecuteDebugStart");
    return CKERR_INVALIDOPERATION;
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
