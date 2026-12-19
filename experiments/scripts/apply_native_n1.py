"""Native Gameplay_Energy prototype, tier 1 scaffolding (on top of S1 + the field-layout fix).
Moves BehaviorLinkPlan into src/CKBehaviorPlan.h, adds BehaviorNative + the graph hook + deopt to CK2,
the context fields, the CMake entry and the headless env switch (BMMO_CK_NATIVE).
The script itself lives in src/CKBehaviorNative.cpp (written separately).
python apply_native_n1.py WORKTREE"""
import pathlib, sys

W = pathlib.Path(sys.argv[1])
CK = W / 'submodule/Ballanced/Source/CK2'


def edit(path, pairs):
    raw = path.read_bytes().decode('utf-8')
    crlf = '\r\n' in raw
    t = raw.replace('\r\n', '\n')
    for old, new, count in pairs:
        n = t.count(old)
        assert n == count, (path.name, old[:60], n)
        t = t.replace(old, new)
    if crlf:
        t = t.replace('\n', '\r\n')
    path.write_bytes(t.encode('utf-8'))


# --- CKBehavior.cpp: the plan struct moves to a header; hook; deopt; drop --------------------------------
cpp = CK / 'src/CKBehavior.cpp'
t = cpp.read_bytes().decode('utf-8').replace('\r\n', '\n')
start = t.index('struct BehaviorLinkPlan {')
end = t.index('};\n', start) + 3
plan_struct = t[start:end]
(CK / 'src/CKBehaviorPlan.h').write_bytes(('''// BallanceMMO: the static execution plan of a behaviour graph (CKContext::SetBehaviorPlanMode)
// and the compiled frames built on it (CKBehaviorNative.cpp).  Private to CK2.
#ifndef CKBEHAVIORPLAN_H
#define CKBEHAVIORPLAN_H

#include <vector>

class CKBehavior;
class CKBehaviorIO;
class CKBehaviorLink;

''' + plan_struct + '''
// A graph's compiled frame: Run does the whole of CKBehavior::Execute's graph
// branch (link phase, sub-behaviours, end of graph) when the graph is in the
// state it was compiled for, and returns FALSE without touching anything
// otherwise, so the interpreter runs the frame.  Every state it changes is
// the interpreter's own (flags, IOs, links, parameters), so it can hand over
// to the interpreter in the middle of a frame (CKBehavior::NativeDeopt).
struct BehaviorNative {
    virtual ~BehaviorNative() {}
    virtual CKBOOL Run(CKBehavior *graph, float delta) = 0;
    // A sub-graph of this graph asks for its own compiled frame (nullptr: none).
    virtual BehaviorNative *BindChild(CKBehavior *child) { return nullptr; }
};

// The compiled scripts: root script name -> binder (nullptr: not this script).
BehaviorNative *BindNativeScript(CKBehavior *root);

#endif // CKBEHAVIORPLAN_H
''').replace('\n', '\r\n').encode('utf-8'))

edit(cpp, [
    (plan_struct, '', 1),
    ('#include "CKProfileTimer.h"\n', '#include "CKProfileTimer.h"\n#include "CKBehaviorPlan.h"\n', 1),
    ('void CKBehavior::PlanInvalidate() {\n    if (m_GraphData)\n        DestroyLinkPlan(m_GraphData->m_LinkPlan);\n}\n',
     'void CKBehavior::PlanInvalidate() {\n    if (m_GraphData)\n        DestroyLinkPlan(m_GraphData->m_LinkPlan);\n    NativeDrop();\n}\n', 1),
    ('BehaviorGraphData::~BehaviorGraphData()\n{\n    DestroyLinkPlan(m_LinkPlan);\n',
     'BehaviorGraphData::~BehaviorGraphData()\n{\n    DestroyLinkPlan(m_LinkPlan);\n    delete m_Native;\n    m_Native = nullptr;\n', 1),
    ('''        CheckIOsActivation();

        int iterationCount = 0;
        int maxIterations = behaviorManager->GetBehaviorMaxIteration();

        while (m_GraphData->m_BehaviorIteratorIndex > 0) {
            if (iterationCount > maxIterations) {
                WarnInfiniteLoop();
                retVal = CKBR_INFINITELOOP;
                break;
            }
            ++iterationCount;

            --m_GraphData->m_BehaviorIteratorIndex;
            CKBehavior *subBehavior = m_GraphData->m_BehaviorIterators[m_GraphData->m_BehaviorIteratorIndex];

            subBehavior->m_Flags &= ~CKBEHAVIOR_RESERVED0;

            subBehavior->Execute(delta);

            behaviorManager->m_CurrentBehavior = this;
            FindNextBehaviorsToExecute(subBehavior);
        }
        CheckBehaviorActivity();
    }
''', '''        // BallanceMMO: a compiled frame (CKBehaviorNative.cpp) when the graph
        // has one and is in the state it was compiled for.
        if (!(m_Context->m_NativeMode && NativeRun(delta))) {
            CheckIOsActivation();
            retVal = RunIteratorStack(delta, 0);
            CheckBehaviorActivity();
        }
    }
''', 1),
])

# Members appended at the end of the file.
t = cpp.read_bytes().decode('utf-8').replace('\r\n', '\n')
t += '''
// The sub-behaviours CheckIOsActivation or FindNextBehaviorsToExecute queued,
// run until the stack is empty (CKBehavior::Execute's loop); iterationCount
// is the number of pops this Execute already did.
int CKBehavior::RunIteratorStack(float delta, int iterationCount) {
    CKBehaviorManager *behaviorManager = m_Context->GetBehaviorManager();
    const int maxIterations = behaviorManager->GetBehaviorMaxIteration();
    int retVal = 0;
    while (m_GraphData->m_BehaviorIteratorIndex > 0) {
        if (iterationCount > maxIterations) {
            WarnInfiniteLoop();
            retVal = CKBR_INFINITELOOP;
            break;
        }
        ++iterationCount;

        --m_GraphData->m_BehaviorIteratorIndex;
        CKBehavior *subBehavior = m_GraphData->m_BehaviorIterators[m_GraphData->m_BehaviorIteratorIndex];

        subBehavior->m_Flags &= ~CKBEHAVIOR_RESERVED0;

        subBehavior->Execute(delta);

        behaviorManager->m_CurrentBehavior = this;
        FindNextBehaviorsToExecute(subBehavior);
    }
    return retVal;
}

// ---- BallanceMMO: compiled frames (CKBehaviorNative.cpp) --------------------

CKBOOL CKBehavior::NativeRun(float delta) {
    BehaviorGraphData *data = m_GraphData;
    BehaviorNative *native = data->m_Native;
    if (!native) {
        if (data->m_NativeTried || m_Context->m_BehaviorPlanMode != 1 || !data->m_LinkPlan)
            return FALSE;
        CKBehavior *parent = GetParent();
        if (parent) {
            // A sub-graph is compiled by its parent's compiled frame.
            BehaviorGraphData *parentData = parent->m_GraphData;
            if (!parentData || !parentData->m_Native)
                return FALSE;
            native = parentData->m_Native->BindChild(this);
        } else {
            native = BindNativeScript(this);
        }
        data->m_NativeTried = TRUE;
        if (!native)
            return FALSE;
        data->m_Native = native;
        ++m_Context->m_NativeBinds;
    }
    if (native->Run(this, delta)) {
        ++m_Context->m_NativeFrames;
        return TRUE;
    }
    ++m_Context->m_NativeMisses;
    return FALSE;
}

void CKBehavior::NativeDrop() {
    if (!m_GraphData)
        return;
    delete m_GraphData->m_Native;
    m_GraphData->m_Native = nullptr;
    m_GraphData->m_NativeTried = FALSE;
}

BehaviorLinkPlan *CKBehavior::NativePlan() {
    if (!m_GraphData || !m_GraphData->m_LinkPlan || m_GraphData->m_LinkPlan->fallback)
        return nullptr;
    return m_GraphData->m_LinkPlan;
}

// The guard every compiled frame starts with: the plan it was compiled
// against is still the graph's, no link source is active (CheckIOsActivation
// would fire nothing) and no delayed link is in flight.
CKBOOL CKBehavior::NativeQuiet(BehaviorLinkPlan *plan) {
    BehaviorGraphData *data = m_GraphData;
    if (m_Context->m_BehaviorPlanMode != 1 || m_Context->m_ProfilingEnabled)
        return FALSE;
    if (!plan || data->m_LinkPlan != plan || plan->fallback || plan->linkCount != data->m_SubBehaviorLinks.Size())
        return FALSE;
    if (!data->m_Links.IsEmpty())
        return FALSE;
    for (CKBehaviorIO *io : plan->pending)
        if (io->IsActive())
            return FALSE;
    return TRUE;
}

// The sub-behaviours are the ones compiled for, in that order, and exactly
// the expected ones are ACTIVE (none queued).
CKBOOL CKBehavior::NativeSubsAre(CKBehavior *const *subs, const CKDWORD *active, int count) {
    XObjectPointerArray &list = m_GraphData->m_SubBehaviors;
    if (list.Size() != count)
        return FALSE;
    for (int i = 0; i < count; ++i) {
        CKBehavior *sub = (CKBehavior *)list[i];
        if (sub != subs[i])
            return FALSE;
        if ((sub->m_Flags & (CKBEHAVIOR_ACTIVE | CKBEHAVIOR_RESERVED0)) != active[i])
            return FALSE;
    }
    return TRUE;
}

// CheckIOsActivation when the guard holds: PlanFire with nothing to fire,
// then the stack BuildIteratorStack would fill (the compiled frame keeps it
// in its own order instead).
void CKBehavior::NativePreamble(BehaviorLinkPlan *plan) {
    for (CKBehaviorLink *link : plan->triggered)
        link->SetOldFlags(link->GetOldFlags() & ~CKBL_OLD_TRIGGERED_THIS_FRAME);
    plan->triggered.clear();
    for (CKBehaviorIO *io : plan->pending)
        io->m_PlanPending = FALSE;
    plan->pending.clear();
    m_GraphData->m_BehaviorIteratorIndex = 0;
}

// One queued sub-behaviour popped and run (the loop body of Execute, without
// the FindNextBehaviorsToExecute that follows).
void CKBehavior::NativeExecSub(CKBehavior *sub, float delta) {
    sub->Execute(delta);
    m_Context->GetBehaviorManager()->m_CurrentBehavior = this;
}

CKDWORD CKBehavior::NativeActiveOutputs(CKBehavior *beh) {
    CKDWORD mask = 0;
    const int count = beh->m_OutputArray.Size();
    for (int i = 0; i < count && i < 32; ++i) {
        CKBehaviorIO *io = (CKBehaviorIO *)beh->m_OutputArray[i];
        if (io && io->IsActive())
            mask |= 1u << i;
    }
    return mask;
}

CKDWORD CKBehavior::NativeActiveInputs(CKBehavior *beh) {
    CKDWORD mask = 0;
    const int count = beh->m_InputArray.Size();
    for (int i = 0; i < count && i < 32; ++i) {
        CKBehaviorIO *io = (CKBehaviorIO *)beh->m_InputArray[i];
        if (io && io->IsActive())
            mask |= 1u << i;
    }
    return mask;
}

// The single link leaving an IO (nullptr if it has none or several).
CKBehaviorLink *CKBehavior::NativeOnlyLink(CKBehaviorIO *io) {
    if (!io || io->m_Links.Size() != 1)
        return nullptr;
    return (CKBehaviorLink *)io->m_Links[0];
}

// FindNextBehaviorsToExecute for a delayed link of an active output.
void CKBehavior::NativeQueueDelayed(CKBehaviorLink *link) {
    PlanSetLinkTriggered(link);
    const int initialDelay = link->GetInitialActivationDelay();
    const CKDWORD oldFlags = link->GetOldFlags();
    if (!link->GetActivationDelay())
        link->SetActivationDelay(initialDelay);
    if ((oldFlags & 1u) == 0) {
        link->SetOldFlags(oldFlags | CKBL_OLD_IN_DELAYED_LIST);
        m_GraphData->m_Links.PushBack(link);
        ++m_Context->m_Stats.BehaviorDelayedLinks;
    }
}

// FindNextBehaviorsToExecute for a delay-0 link into a sub-behaviour's input,
// when that sub-behaviour is not queued and the stack is empty: it becomes
// the only entry and runs next (the caller runs it).
void CKBehavior::NativeFireToIdle(CKBehaviorLink *link) {
    PlanSetLinkTriggered(link);
    CKBehaviorIO *dstIO = link->GetOutBehaviorIO();
    dstIO->Activate(TRUE);
    dstIO->GetOwner()->ModifyFlags(CKBEHAVIOR_ACTIVE, 0);
}

// Hand the rest of the frame to the interpreter: `current` just ran and its
// outputs are not the compiled ones; `rest` (in run order) were still queued.
void CKBehavior::NativeDeopt(CKBehavior *const *rest, int restCount, CKBehavior *current, int pops, float delta) {
    BehaviorGraphData *data = m_GraphData;
    const int subCount = data->m_SubBehaviors.Size();
    if (subCount > data->m_BehaviorIteratorCount) {
        delete[] data->m_BehaviorIterators;
        data->m_BehaviorIterators = new CKBehavior *[subCount];
        data->m_BehaviorIteratorCount = (CKWORD)subCount;
    }
    int index = 0;
    for (int k = restCount - 1; k >= 0; --k) {
        rest[k]->ModifyFlags(CKBEHAVIOR_RESERVED0, 0);
        data->m_BehaviorIterators[index++] = rest[k];
    }
    data->m_BehaviorIteratorIndex = (CKWORD)index;
    ++m_Context->m_NativeDeopts;
    if (current)
        FindNextBehaviorsToExecute(current);
    RunIteratorStack(delta, pops);
    CheckBehaviorActivity();
}
'''
cpp.write_bytes(t.replace('\n', '\r\n').encode('utf-8'))

# --- CKBehavior.h ---------------------------------------------------------------------------------------
h = CK / 'include/CKBehavior.h'
edit(h, [
    ('struct BehaviorLinkPlan;   // BallanceMMO: CKBehavior.cpp\n',
     'struct BehaviorLinkPlan;   // BallanceMMO: src/CKBehaviorPlan.h\nstruct BehaviorNative;     // BallanceMMO: src/CKBehaviorPlan.h\n', 1),
    ('    BehaviorLinkPlan *m_LinkPlan;   // BallanceMMO: built by CheckIOsActivation (CKContext::SetBehaviorPlanMode)\n',
     '    BehaviorLinkPlan *m_LinkPlan;   // BallanceMMO: built by CheckIOsActivation (CKContext::SetBehaviorPlanMode)\n'
     '    BehaviorNative *m_Native;       // BallanceMMO: the compiled frame (CKContext::m_NativeMode)\n'
     '    CKBOOL m_NativeTried;           // BallanceMMO: looked for one since the last structure change\n', 1),
    ('        m_LinkPlan = nullptr;\n', '        m_LinkPlan = nullptr;\n        m_Native = nullptr;\n        m_NativeTried = FALSE;\n', 2),
    ('    static void PlanSetLinkTriggered(CKBehaviorLink *link);   // sets the TRIGGERED bit, tracked for a planned graph\n',
     '''    static void PlanSetLinkTriggered(CKBehaviorLink *link);   // sets the TRIGGERED bit, tracked for a planned graph
    int RunIteratorStack(float delta, int iterationCount);    // Execute's loop over the queued sub-behaviours

    // BallanceMMO: compiled frames (CKBehaviorNative.cpp, CKContext::m_NativeMode).
    CKBOOL NativeRun(float delta);                            // the graph's compiled frame ran (else interpret)
    void NativeDrop();                                        // structure changed: compile again when next run
    CKBOOL NativeQuiet(BehaviorLinkPlan *plan);               // guard: plan current, no source active, no delayed link
    CKBOOL NativeSubsAre(CKBehavior *const *subs, const CKDWORD *active, int count);
    void NativePreamble(BehaviorLinkPlan *plan);              // CheckIOsActivation when the guard holds
    void NativeExecSub(CKBehavior *sub, float delta);         // a popped sub-behaviour runs
    void NativeQueueDelayed(CKBehaviorLink *link);            // FindNext: a delayed link fires
    void NativeFireToIdle(CKBehaviorLink *link);              // FindNext: delay 0 into an idle sub, empty stack
    void NativeDeopt(CKBehavior *const *rest, int restCount, CKBehavior *current, int pops, float delta);
    static CKDWORD NativeActiveOutputs(CKBehavior *beh);
    static CKDWORD NativeActiveInputs(CKBehavior *beh);
    static CKBehaviorLink *NativeOnlyLink(CKBehaviorIO *io);
    void NativeEnd() { CheckBehaviorActivity(); }             // the end of the graph's Execute
    BehaviorLinkPlan *NativePlan();                           // the graph's plan if it is usable (no fallback)
''', 1),
])

# --- CKContext ------------------------------------------------------------------------------------------
edit(CK / 'include/CKContext.h', [
    ('    int m_PlanMismatches;  // mode 2: scans where the plan disagreed with the full scan\n',
     '''    int m_PlanMismatches;  // mode 2: scans where the plan disagreed with the full scan
    // BallanceMMO: compiled frames (CKBehaviorNative.cpp): 0 off, 1 compiled
    // scheduling with the building blocks' own functions, 2 also the hot blocks
    // inline.  Needs m_BehaviorPlanMode 1.
    int m_NativeMode;
    int m_NativeBinds;     // compiled frames bound to a graph
    int m_NativeFrames;    // graph Executes run by a compiled frame
    int m_NativeMisses;    // ... where the guard sent the frame to the interpreter
    int m_NativeDeopts;    // ... handed to the interpreter in the middle
''', 1),
])
edit(CK / 'src/CKContext.cpp', [
    ('    m_PlanMismatches = 0;\n',
     '    m_PlanMismatches = 0;\n    m_NativeMode = 0;\n    m_NativeBinds = 0;\n    m_NativeFrames = 0;\n'
     '    m_NativeMisses = 0;\n    m_NativeDeopts = 0;\n', 1),
])

# --- CMake ----------------------------------------------------------------------------------------------
edit(CK / 'src/CMakeLists.txt', [
    ('        CKBehavior.cpp\n', '        CKBehavior.cpp\n        CKBehaviorNative.cpp\n', 1),
])

# --- headless engine -----------------------------------------------------------------------------------
edit(W / 'BallanceMMOServer/sim/headless_engine.cpp', [
    ('            context->SetBehaviorPlanMode(mode && *mode ? std::atoi(mode) : 1);\n        }\n',
     '            context->SetBehaviorPlanMode(mode && *mode ? std::atoi(mode) : 1);\n'
     '            // BallanceMMO prototype: compiled frames (BMMO_CK_NATIVE 1 / 2), off by default.\n'
     '            const char* native = std::getenv("BMMO_CK_NATIVE");\n'
     '            context->m_NativeMode = native && *native ? std::atoi(native) : 0;\n        }\n', 1),
    ('        if (context_) {\n            context_->Reset();',
     '        if (context_ && context_->m_NativeMode)\n'
     '            std::fprintf(stderr, "ck native: mode=%d binds=%d frames=%d misses=%d deopts=%d\\n",\n'
     '                         context_->m_NativeMode, context_->m_NativeBinds, context_->m_NativeFrames,\n'
     '                         context_->m_NativeMisses, context_->m_NativeDeopts);\n'
     '        if (context_) {\n            context_->Reset();', 1),
])
print('patched')
