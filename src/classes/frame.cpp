// The script phase of a frame: CKBehaviorManager::Execute with what belongs to it, and CKBehavior::Execute, which hands
// a script to the engine's runner (own/runner.hpp).
//
// The rules follow src/CKBehaviorManager.cpp and CKBeObject::ExecuteBehaviors of doyaGu's CK2
// (https://github.com/doyaGu/CK2, Apache License 2.0), at Swung0x48/CK2 50fb908; this file stays under that license.
// Changed by reCK2: the manager runs an object's scripts itself, compiling has its own place before the first script,
// and a clock is read only for a host that wants the times.

#include <optional>

#include "VxTimeProfiler.h"
#include "access.hpp"
#ifdef RECK2_ENGINE_RUNTIME
#include "../blocks/runtime.hpp"
#endif

#ifndef RECK2_NO_SCRIPT_PROFILE
#include "CKScriptProfile.h"
#else
// The stand-in world is built from headers without reCK2's patches, which have no profile.
struct CKScriptProfile {
    bool PerScript = false;
    int Frames = 0;
    double PhaseMs = 0.0;
    void Execute(CKBehavior*, float) {}
};
#endif

namespace bf = reck2::program::behavior_flags;
using reck2::own::Access;
using reck2::own::Sleepers;

namespace {

CKScriptProfile* profile_of([[maybe_unused]] CKContext& context) {
#ifndef RECK2_NO_SCRIPT_PROFILE
    return context.GetScriptProfile();
#else
    return nullptr;
#endif
}

// The stand-in world supplies its VM. A CK host need not know about runners.
reck2::own::ScriptRunner* runner_for(reck2::own::Engine& engine, [[maybe_unused]] CKContext& context) {
#ifdef RECK2_ENGINE_RUNTIME
    if (!engine.runner)
        reck2::blocks::install_interpreter(context);
#endif
    return engine.runner;
}

// What was asked for a script since the last frame. A script can come or go with it, so the count is read every time.
void activate_scripts(CKBeObject& object) {
    for (int i = 0; i < object.GetScriptCount(); ++i) {
        CKBehavior* const script = object.GetScript(i);
        const CKDWORD flags = script ? Access::asked(*script) : 0;
        if (!(flags & (bf::ActivateNextFrame | bf::DeactivateNextFrame)))
            continue;
        script->Activate((flags & bf::ActivateNextFrame) != 0, (flags & bf::ResetNextFrame) != 0);
        script->ModifyFlags(0, bf::ActivateNextFrame | bf::DeactivateNextFrame | bf::ResetNextFrame);
    }
}

// The scripts of the object at `place`, as many as there are before the first. Whether one was active: a skipped one is,
// it only does not run, so its object keeps its place; so is one that sleeps.
bool run_scripts(CKBeObject& object, std::size_t place, float delta, CKScriptProfile* profile, Sleepers& sleepers) {
    bool active = false;
    const int count = object.GetScriptCount();
    for (int i = 0; i < count; ++i) {
        CKBehavior* const script = object.GetScript(i);
        if (!script || !script->IsActive())
            continue;
        active = true;
        if ((Access::asked(*script) & bf::Skipped) || sleepers.asleep(Access::id(script)))
            continue;
        sleepers.at(place, static_cast<std::size_t>(i));
        const reck2::program::BehaviorId id = Access::id(script);
        if (profile && profile->PerScript)
            profile->Execute(script, delta);
        else
            script->Execute(delta);
        sleepers.ran(id);
    }
    sleepers.at(place + 1, 0);
    return active;
}

// Whether the next visit of the object does something: runs a script, or finds that none is active and lets the object
// go.
bool to_visit(CKBeObject& object, const Sleepers& sleepers) {
    bool active = false;
    for (int i = 0; i < object.GetScriptCount(); ++i) {
        CKBehavior* const script = object.GetScript(i);
        if (!script)
            continue;
        const bool on = script->IsActive() != FALSE;
        if (on && !(Access::asked(*script) & bf::Skipped) && !sleepers.asleep(Access::id(script)))
            return true;
        active |= on;
    }
    return !active;
}

void leave_out(CKBeObject& object, std::size_t place, Sleepers& sleepers) {
    for (int i = 0; i < object.GetScriptCount(); ++i)
        if (CKBehavior* const script = object.GetScript(i))
            sleepers.stay(place, Access::id(script));
    sleepers.leave_out(place);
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
    auto* const runner = runner_for(*engine_, context);
    if (!runner)
        return CKERR_NOTINITIALIZED;
    context.m_DeferDestroyObjects = TRUE;
    context.m_BehaviorContext.CurrentScene = context.GetCurrentScene();
    context.m_BehaviorContext.DeltaTime = delta;

    CKScriptProfile* const profile = profile_of(context);
    const bool timed = context.m_ProfilingEnabled != FALSE;  // the engine's own statistics
    std::optional<VxTimeProfiler> phase;
    if (profile || timed)
        phase.emplace();

    ManageObjectsActivity();
    Sleepers& sleepers = engine_->sleepers;
    // An editor's statistics show every script.
    sleepers.begin(m_BeObjects.Begin(), static_cast<std::size_t>(m_BeObjects.Size()), timed);
    if (sleepers.take_asked())
        for (int i = 0; i < m_BeObjects.Size(); ++i)
            if (auto* const object = static_cast<CKBeObject*>(m_BeObjects[i]))
                activate_scripts(*object);
    runner->prepare();

    for (std::size_t i = sleepers.next(0); i < static_cast<std::size_t>(m_BeObjects.Size()); i = sleepers.next(i + 1)) {
        auto* const object = static_cast<CKBeObject*>(m_BeObjects[static_cast<int>(i)]);
        if (!object)
            continue;
        sleepers.at(i, 0);
        const bool character = object->GetClassID() == CKCID_CHARACTER;
        if (character && static_cast<CKCharacter*>(object)->IsAutomaticProcess())
            static_cast<CKCharacter*>(object)->ProcessAnimation(delta);

        std::optional<VxTimeProfiler> scripts;
        if (timed) {
            ++context.m_Stats.ActiveObjectsExecuted;
            object->ResetExecutionTime();
            scripts.emplace();
        }
        if (!run_scripts(*object, i, delta, profile, sleepers) && !character)
            RemoveObjectNextFrame(object);
        else if (!character && !to_visit(*object, sleepers))
            leave_out(*object, i, sleepers);
        if (timed) {
            const float elapsed = scripts->Current();
            const float time = script_times(*object) + elapsed;  // both, as in CK
            [time](auto& of) {  // an engine's objects have it in the world's memory (sdk/patches/0132), plain CK2's have not
                if constexpr (requires { of.m_ObjectState; })
                    reck2::state::write(&of.m_ObjectState->last_execution_time, of.m_ObjectState->last_execution_time + time);
                else
                    of.m_LastExecutionTime += time;
            }(*object);
            context.m_Stats.BehaviorCodeExecution += elapsed;
        }
    }

    sleepers.end();
    if (profile)
        sleepers.settle();  // it counts what was left out too

    if (phase)
        context.m_Stats.TotalBehaviorExecution = phase->Current();
    if (profile) {
        ++profile->Frames;
        profile->PhaseMs += context.m_Stats.TotalBehaviorExecution;
    }
    context.m_DeferDestroyObjects = FALSE;
    return CK_OK;
}

CKBOOL CKBehaviorManager::ScriptsReady() {
    auto* const runner = runner_for(*engine_, *m_Context);
    return runner && runner->ready();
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
        } else if (m_BeObjects.AddIfNotHere(object)) {  // as many requests to come as to go: it comes
            came = true;
        }
    }
    m_BeObjectNextFrame.Clear();
    engine_->sleepers.order_changed();
    if (came)
        SortObjects();
}

// CK lists here the behaviors that ran in the last frame and marks them. reCK2 does neither; what somebody else puts
// into the public list goes as it does in CK.
CKERROR CKBehaviorManager::PreProcess() {
    m_Behaviors.Resize(0);
    return CK_OK;
}

int CKBehavior::Execute(float delta) {
    CKContext& context = *m_Context;
    auto* const runner = runner_for(*engine_, context);
    if (!runner)
        return CKBR_GENERICERROR;
    CKBehaviorManager& manager = *context.GetBehaviorManager();
    manager.m_CurrentBehavior = this;
    if (!node_->parent) {
        engine_->sleepers.wake_script(id_);  // somebody else than the phase runs it
    } else {  // its graph did not call it, and finds outputs open that it did not see
        engine_->touched(id_);
    }
    ++context.m_Stats.BehaviorsExecuted;
    std::optional<VxTimeProfiler> time;
    if (context.m_ProfilingEnabled)
        time.emplace();
    const int result = runner->run(id_, delta);
    if (time)
        execution_time_ += time->Current();
    manager.m_CurrentBehavior = nullptr;
    return result;
}
