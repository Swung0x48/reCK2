"""CK static execution plan, step S3a: the stack of active sub-behaviours is built from a candidate set instead of a
scan of every sub-behaviour.  python apply_plan_s3.py WORKTREE   (on top of apply_plan_s1.py; CRLF kept)"""
import pathlib, sys

CK2 = pathlib.Path(sys.argv[1]) / 'submodule/Ballanced/Source/CK2'


def patch(path, edits):
    raw = path.read_bytes().decode('utf-8')
    crlf = '\r\n' in raw
    text = raw.replace('\r\n', '\n')
    if 'm_PlanParent' in text:
        sys.exit(f'{path}: already patched')
    for old, new, count in edits:
        n = text.count(old)
        if n != count:
            sys.exit(f'{path}: anchor found {n} times (want {count}):\n{old}')
        text = text.replace(old, new)
    if crlf:
        text = text.replace('\n', '\r\n')
    path.write_bytes(text.encode('utf-8'))
    print('patched', path)


patch(CK2 / 'include/CKBehavior.h', [(
    '''    static void PlanSetLinkTriggered(CKBehaviorLink *link);   // sets the TRIGGERED bit, tracked for a planned graph
''',
    '''    static void PlanSetLinkTriggered(CKBehaviorLink *link);   // sets the TRIGGERED bit, tracked for a planned graph
    void PlanBuildStack(BehaviorLinkPlan *plan, CKBOOL check);   // the stack from the plan's candidates
    // As a sub-behaviour of a planned graph: that graph, this behaviour's
    // position in its m_SubBehaviors, and whether it is in the plan's
    // candidate list (every ACTIVE sub-behaviour is).
    CKBehavior *m_PlanParent;
    int m_PlanSubIndex;
    CKBOOL m_PlanCandidate;
    void PlanFlagsChanged(CKDWORD oldFlags)
    {
        if (!(oldFlags & CKBEHAVIOR_ACTIVE) && (m_Flags & CKBEHAVIOR_ACTIVE) && m_PlanParent)
            PlanSubActivated();
    }
    void PlanSubActivated();
''', 1)])

cb = CK2 / 'src/CKBehavior.cpp'
patch(cb, [
    # plan data
    ('''    int linkCount = 0;
    bool fallback = false;
};''',
     '''    int linkCount = 0;
    bool fallback = false;
    // S3a: the sub-behaviours (m_PlanParent = this graph) and the candidates
    // for the stack, by position in m_SubBehaviors (every ACTIVE one is in).
    std::vector<CKBehavior *> subs;
    std::vector<int> candidates;
    std::vector<int> stackScratch;
    std::vector<int> stackExpected;
    int subCount = 0;
};''', 1),
    ('''    for (CKBehaviorLink *link : plan->links)
        link->m_PlanGraph = nullptr;
    delete plan;''',
     '''    for (CKBehaviorLink *link : plan->links)
        link->m_PlanGraph = nullptr;
    for (CKBehavior *sub : plan->subs) {
        sub->m_PlanParent = nullptr;
        sub->m_PlanSubIndex = -1;
        sub->m_PlanCandidate = FALSE;
    }
    delete plan;''', 1),
    ('''void CKBehavior::PlanLinkTriggered(CKBehaviorLink *link) {''',
     '''// A sub-behaviour turned ACTIVE (SetFlags, ModifyFlags, Activate, the end
// of its own graph execution): into its parent's candidates, once.
void CKBehavior::PlanSubActivated() {
    if (m_PlanCandidate)
        return;
    BehaviorGraphData *data = m_PlanParent->m_GraphData;
    if (!data || !data->m_LinkPlan)
        return;
    m_PlanCandidate = TRUE;
    data->m_LinkPlan->candidates.push_back(m_PlanSubIndex);
}

void CKBehavior::PlanLinkTriggered(CKBehaviorLink *link) {''', 1),
    # build: conflict check and registration of the sub-behaviours
    ('''    XObjectPointerArray &links = data->m_SubBehaviorLinks;
    const int n = links.Size();
    plan->linkCount = n;''',
     '''    XObjectPointerArray &links = data->m_SubBehaviorLinks;
    const int n = links.Size();
    plan->linkCount = n;
    XObjectPointerArray &subs = data->m_SubBehaviors;
    plan->subCount = subs.Size();
    for (int idx = 0; idx < plan->subCount; ++idx) {
        CKBehavior *sub = (CKBehavior *)subs[idx];
        if (sub && sub != graph && sub->m_PlanParent && sub->m_PlanParent != graph) {
            plan->fallback = true;
            ++context->m_PlanFallbacks;
            return plan;
        }
    }''', 1),
    ('''    for (CKBehaviorIO *io : plan->sources) {
        if (io->IsActive()) {
            io->m_PlanPending = TRUE;
            plan->pending.push_back(io);
        }
    }
    return plan;''',
     '''    for (CKBehaviorIO *io : plan->sources) {
        if (io->IsActive()) {
            io->m_PlanPending = TRUE;
            plan->pending.push_back(io);
        }
    }
    for (int idx = 0; idx < plan->subCount; ++idx) {
        CKBehavior *sub = (CKBehavior *)subs[idx];
        if (!sub || sub == graph || sub->m_PlanParent == graph)
            continue;
        sub->m_PlanParent = graph;
        sub->m_PlanSubIndex = idx;
        sub->m_PlanCandidate = FALSE;
        plan->subs.push_back(sub);
        if (sub->m_Flags & CKBEHAVIOR_ACTIVE) {
            sub->m_PlanCandidate = TRUE;
            plan->candidates.push_back(idx);
        }
    }
    return plan;''', 1),
    # validity and the plan path
    ('''        if (plan && plan->linkCount != m_GraphData->m_SubBehaviorLinks.Size()) {''',
     '''        if (plan && (plan->linkCount != m_GraphData->m_SubBehaviorLinks.Size()
                     || plan->subCount != m_GraphData->m_SubBehaviors.Size())) {''', 1),
    ('''        PlanFire(plan, planMode == 2);
        BuildIteratorStack();
        return;''',
     '''        PlanFire(plan, planMode == 2);
        PlanBuildStack(plan, planMode == 2);
        return;''', 1),
    ('''
void CKBehavior::PlanFire(BehaviorLinkPlan *plan, CKBOOL check) {''',
     '''
// S3a: BuildIteratorStack from the candidates.  The full scan pushes, for
// k = count-1 .. 0, every ACTIVE sub-behaviour other than the graph itself,
// so the candidates still ACTIVE are pushed in decreasing position; those no
// longer ACTIVE leave the list (they come back when they turn ACTIVE again).
void CKBehavior::PlanBuildStack(BehaviorLinkPlan *plan, CKBOOL check) {
    BehaviorGraphData *data = m_GraphData;
    data->m_BehaviorIteratorIndex = 0;
    const int subBehaviorCount = data->m_SubBehaviors.Size();
    if (subBehaviorCount > data->m_BehaviorIteratorCount) {
        delete[] data->m_BehaviorIterators;
        data->m_BehaviorIterators = new CKBehavior *[subBehaviorCount];
        data->m_BehaviorIteratorCount = (CKWORD)subBehaviorCount;
    }

    std::vector<int> &cand = plan->candidates;
    std::sort(cand.begin(), cand.end(), [](int a, int b) { return a > b; });
    plan->stackScratch.clear();
    for (int idx : cand) {
        CKBehavior *sub = (CKBehavior *)data->m_SubBehaviors[idx];
        if (sub->m_Flags & CKBEHAVIOR_ACTIVE)
            plan->stackScratch.push_back(idx);
        else
            sub->m_PlanCandidate = FALSE;
    }

    if (check) {
        plan->stackExpected.clear();
        for (int k = subBehaviorCount - 1; k >= 0; --k) {
            CKBehavior *subBeh = (CKBehavior *)data->m_SubBehaviors[k];
            if (subBeh != this && subBeh && (subBeh->m_Flags & CKBEHAVIOR_ACTIVE))
                plan->stackExpected.push_back(k);
        }
        if (plan->stackExpected != plan->stackScratch) {
            if (++m_Context->m_PlanMismatches <= 20) {
                fprintf(stderr, "ck plan stack mismatch: graph %s (#%u): plan pushes %d, the full scan %d\\n",
                        GetName() ? GetName() : "?", (unsigned)GetID(), (int)plan->stackScratch.size(),
                        (int)plan->stackExpected.size());
            }
            // The full scan's stack, and its blocks as the candidates.
            for (int idx : plan->stackScratch)
                ((CKBehavior *)data->m_SubBehaviors[idx])->m_PlanCandidate = FALSE;
            plan->stackScratch.swap(plan->stackExpected);
            for (int idx : plan->stackScratch)
                ((CKBehavior *)data->m_SubBehaviors[idx])->m_PlanCandidate = TRUE;
        }
    }

    cand.swap(plan->stackScratch);
    for (int idx : cand) {
        CKBehavior *subBeh = (CKBehavior *)data->m_SubBehaviors[idx];
        subBeh->ModifyFlags(CKBEHAVIOR_RESERVED0, 0);
        data->m_BehaviorIterators[data->m_BehaviorIteratorIndex++] = subBeh;
    }
}

void CKBehavior::PlanFire(BehaviorLinkPlan *plan, CKBOOL check) {''', 1),
    # flag writes that can set ACTIVE
    ('''void CKBehavior::SetFlags(CK_BEHAVIOR_FLAGS flags) {
    m_Flags = flags;
}''',
     '''void CKBehavior::SetFlags(CK_BEHAVIOR_FLAGS flags) {
    const CKDWORD old = m_Flags;
    m_Flags = flags;
    PlanFlagsChanged(old);
}''', 1),
    ('''CK_BEHAVIOR_FLAGS CKBehavior::ModifyFlags(CKDWORD Add, CKDWORD Remove) {
    m_Flags = (m_Flags | Add) & ~Remove;
    return (CK_BEHAVIOR_FLAGS) m_Flags;''',
     '''CK_BEHAVIOR_FLAGS CKBehavior::ModifyFlags(CKDWORD Add, CKDWORD Remove) {
    const CKDWORD old = m_Flags;
    m_Flags = (m_Flags | Add) & ~Remove;
    PlanFlagsChanged(old);
    return (CK_BEHAVIOR_FLAGS) m_Flags;''', 1),
    ('''    if (breset || m_Flags == CKBEHAVIOR_NONE)
        Reset();
    if (Active)
        m_Flags |= CKBEHAVIOR_ACTIVE;
    else''',
     '''    if (breset || m_Flags == CKBEHAVIOR_NONE)
        Reset();
    if (Active) {
        const CKDWORD old = m_Flags;
        m_Flags |= CKBEHAVIOR_ACTIVE;
        PlanFlagsChanged(old);
    } else''', 1),
    ('''    if (!m_GraphData->m_Links.IsEmpty()) {
        m_Flags |= CKBEHAVIOR_ACTIVE;
        return;
    }''',
     '''    if (!m_GraphData->m_Links.IsEmpty()) {
        const CKDWORD old = m_Flags;
        m_Flags |= CKBEHAVIOR_ACTIVE;
        PlanFlagsChanged(old);
        return;
    }''', 1),
    # load / copy of a sub-behaviour: its parent's plan is rebuilt from what it reads after
    ('''    if (!chunk)
        return CKERR_INVALIDPARAMETER;
    PlanInvalidate();
''',
     '''    if (!chunk)
        return CKERR_INVALIDPARAMETER;
    PlanInvalidate();
    if (m_PlanParent)
        m_PlanParent->PlanInvalidate();
''', 1),
    ('''    if (!src)
        return CKERR_INVALIDPARAMETER;
    PlanInvalidate();
''',
     '''    if (!src)
        return CKERR_INVALIDPARAMETER;
    PlanInvalidate();
    if (m_PlanParent)
        m_PlanParent->PlanInvalidate();
''', 1),
    # structure of m_SubBehaviors
    ('''CKERROR CKBehavior::AddSubBehavior(CKBehavior *cbk) {
    if (!m_GraphData || !cbk || cbk == this)
        return CKERR_INVALIDPARAMETER;
''',
     '''CKERROR CKBehavior::AddSubBehavior(CKBehavior *cbk) {
    if (!m_GraphData || !cbk || cbk == this)
        return CKERR_INVALIDPARAMETER;
    PlanInvalidate();
''', 1),
    ('''CKBehavior *CKBehavior::RemoveSubBehavior(CKBehavior *cbk) {
    if (!m_GraphData)
        return nullptr;''',
     '''CKBehavior *CKBehavior::RemoveSubBehavior(CKBehavior *cbk) {
    if (!m_GraphData)
        return nullptr;
    PlanInvalidate();''', 1),
    ('''CKBehavior *CKBehavior::RemoveSubBehavior(int pos) {
    if (!m_GraphData)
        return nullptr;
''',
     '''CKBehavior *CKBehavior::RemoveSubBehavior(int pos) {
    if (!m_GraphData)
        return nullptr;
    PlanInvalidate();
''', 1),
    ('''void CKBehavior::SortSubs() {
    if (m_GraphData)''',
     '''void CKBehavior::SortSubs() {
    PlanInvalidate();
    if (m_GraphData)''', 1),
    # lifetime
    ('''CKBehavior::CKBehavior(CKContext *Context, CKSTRING name) : CKSceneObject(Context, name) {
    m_LastExecutionTime = 0.0f;''',
     '''CKBehavior::CKBehavior(CKContext *Context, CKSTRING name) : CKSceneObject(Context, name) {
    m_PlanParent = nullptr;
    m_PlanSubIndex = -1;
    m_PlanCandidate = FALSE;
    m_LastExecutionTime = 0.0f;''', 1),
    ('''CKBehavior::~CKBehavior() {
''',
     '''CKBehavior::~CKBehavior() {
    if (m_PlanParent)
        m_PlanParent->PlanInvalidate();
''', 1),
    ('''void CKBehavior::PreDelete() {
''',
     '''void CKBehavior::PreDelete() {
    if (m_PlanParent)
        m_PlanParent->PlanInvalidate();
''', 1),
])
