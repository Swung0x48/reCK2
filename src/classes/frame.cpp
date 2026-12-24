// The script phase of a frame: CKBehaviorManager::Execute with what belongs to it, and CKBehavior::Execute, which hands
// a script to the engine's runner (own/runner.hpp).
//
// The rules follow src/CKBehaviorManager.cpp and CKBeObject::ExecuteBehaviors of doyaGu's CK2
// (https://github.com/doyaGu/CK2, Apache License 2.0), at Swung0x48/CK2 18ad761; this file stays under that licence.
// Changed by reCK2: the manager runs an object's scripts itself, compiling has its own place before the first script,
// and a clock is read only for a host that wants the times.

#include <optional>

#include "VxTimeProfiler.h"
#include "access.hpp"

#if __has_include("CKScriptProfile.h")
#include "CKScriptProfile.h"
#else
// The headers without reCK2's patches (the stand-in world's) have no profile.
struct CKScriptProfile {
    bool PerScript = false;
    int Frames = 0;
    double PhaseMs = 0.0;
    void Execute(CKBehavior*, float) {}
};
#endif

namespace bf = reck2::program::behavior_flags;
using reck2::own::Access;

namespace {

CKScriptProfile* profile_of([[maybe_unused]] CKContext& context) {
#ifdef CKSCRIPTPROFILE_H
    return context.GetScriptProfile();
#else
    return nullptr;
#endif
}

// Without a runner no script can run. A world installs one before its first frame.
bool can_run(CKContext* context, const char* member) {
    if (Access::engine(context).runner)
        return true;
    context->OutputToConsoleEx(const_cast<CKSTRING>("%s : nobody runs scripts here"), member);
    return false;
}

// What was asked for a script since the last frame. A script can come or go with it, so the count is read every time.
void activate_scripts(CKBeObject& object) {
    for (int i = 0; i < object.GetScriptCount(); ++i) {
        CKBehavior* const script = object.GetScript(i);
        const CKDWORD flags = script ? Access::flags(*script) : 0;
        if (!(flags & (bf::ActivateNextFrame | bf::DeactivateNextFrame)))
            continue;
        script->Activate((flags & bf::ActivateNextFrame) != 0, (flags & bf::ResetNextFrame) != 0);
        script->ModifyFlags(0, bf::ActivateNextFrame | bf::DeactivateNextFrame | bf::ResetNextFrame);
    }
}

// The scripts of an object, as many as there are before the first. Whether one was active: a skipped one is, it only
// does not run, so its object keeps its place.
bool run_scripts(CKBeObject& object, float delta, CKScriptProfile* profile) {
    bool active = false;
    const int count = object.GetScriptCount();
    for (int i = 0; i < count; ++i) {
        CKBehavior* const script = object.GetScript(i);
        if (!script || !script->IsActive())
            continue;
        active = true;
        if (Access::flags(*script) & bf::Skipped)
            continue;
        if (profile && profile->PerScript)
            profile->Execute(script, delta);
        else
            script->Execute(delta);
    }
    return active;
}

float script_times(CKBeObject& object) {
    float sum = 0.0f;
    for (int i = 0; i < object.GetScriptCount(); ++i)
        if (CKBehavior* const script = object.GetScript(i))
            sum += script->GetLastExecutionTime();
    return sum;
}

}  // namespace

// An object destroyed meanwhile stays until the phase ends (m_DeferDestroyObjects), so no pointer here can go stale.
// The lists are walked by position: a script may ask for a sort.
CKERROR CKBehaviorManager::Execute(float delta) {
    CKContext& context = *m_Context;
    if (!can_run(&context, "CKBehaviorManager::Execute"))
        return CK_OK;
    context.m_DeferDestroyObjects = TRUE;
    context.m_BehaviorContext.CurrentScene = context.GetCurrentScene();
    context.m_BehaviorContext.DeltaTime = delta;

    CKScriptProfile* const profile = profile_of(context);
    const bool timed = context.m_ProfilingEnabled != FALSE;  // the engine's own statistics
    std::optional<VxTimeProfiler> phase;
    if (profile || timed)
        phase.emplace();

    ManageObjectsActivity();
    for (int i = 0; i < m_BeObjects.Size(); ++i)
        if (auto* const object = static_cast<CKBeObject*>(m_BeObjects[i]))
            activate_scripts(*object);
    engine_->runner->prepare();

    for (int i = 0; i < m_BeObjects.Size(); ++i) {
        auto* const object = static_cast<CKBeObject*>(m_BeObjects[i]);
        if (!object)
            continue;
        const bool character = object->GetClassID() == CKCID_CHARACTER;
        if (character && static_cast<CKCharacter*>(object)->IsAutomaticProcess())
            static_cast<CKCharacter*>(object)->ProcessAnimation(delta);

        std::optional<VxTimeProfiler> scripts;
        if (timed) {
            ++context.m_Stats.ActiveObjectsExecuted;
            object->ResetExecutionTime();
            scripts.emplace();
        }
        if (!run_scripts(*object, delta, profile) && !character)
            RemoveObjectNextFrame(object);
        if (timed) {
            const float elapsed = scripts->Current();
            object->m_LastExecutionTime += script_times(*object) + elapsed;  // both, as in CK
            context.m_Stats.BehaviorCodeExecution += elapsed;
        }
    }

    if (phase)
        context.m_Stats.TotalBehaviorExecution = phase->Current();
    if (profile) {
        ++profile->Frames;
        profile->PhaseMs += context.m_Stats.TotalBehaviorExecution;
    }
    context.m_DeferDestroyObjects = FALSE;
    return CK_OK;
}

// What was asked for the objects since the last frame, in the order of the table. A sort puts equal priorities in
// another order, so it happens only when an object came.
void CKBehaviorManager::ManageObjectsActivity() {
    if (m_BeObjectNextFrame.Size() == 0)
        return;
    bool came = false;
    for (BeObjectTableIt it = m_BeObjectNextFrame.Begin(); it != m_BeObjectNextFrame.End(); ++it) {
        auto* const object = static_cast<CKBeObject*>(m_Context->GetObject(it.GetKey()));
        if (!object)
            continue;
        if (*it < 0) {
            object->ResetExecutionTime();
            m_BeObjects.Remove(object);
        } else if (*it > 0 && m_BeObjects.AddIfNotHere(object)) {
            came = true;
        }
    }
    m_BeObjectNextFrame.Clear();
    if (came)
        SortObjects();
}

// A frame in single steps: the debugger's (CKDebugContext) runs the scripts.
CKERROR CKBehaviorManager::ExecuteDebugStart(float delta) {
    m_Context->m_Stats.TotalBehaviorExecution = 0.0f;
    m_Context->m_BehaviorContext.CurrentScene = m_Context->GetCurrentScene();
    m_Context->m_BehaviorContext.DeltaTime = delta;
    ManageObjectsActivity();
    m_Context->m_DebugContext->Init(m_BeObjects, delta);
    return CK_OK;
}

// CK lists here the behaviors that ran in the last frame and marks them. reCK2 does neither; what somebody else puts
// into the public list goes as it does in CK.
CKERROR CKBehaviorManager::PreProcess() {
    m_Behaviors.Resize(0);
    return CK_OK;
}

int CKBehavior::Execute(float delta) {
    CKContext& context = *m_Context;
    if (!can_run(&context, "CKBehavior::Execute"))
        return CKBR_OK;
    CKBehaviorManager& manager = *context.GetBehaviorManager();
    manager.m_CurrentBehavior = this;
    ++context.m_Stats.BehaviorsExecuted;
    std::optional<VxTimeProfiler> time;
    if (context.m_ProfilingEnabled)
        time.emplace();
    const int result = engine_->runner->run(id_, delta);
    if (time)
        execution_time_ += time->Current();
    manager.m_CurrentBehavior = nullptr;
    return result;
}
