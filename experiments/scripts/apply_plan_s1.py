"""CK static execution plan, step S1: CheckIOsActivation reads an active-source set instead of scanning every link.
python apply_plan_s1.py WORKTREE   (Ballanced CK2 + BallanceMMO headless engine; exact anchors, CRLF kept)"""
import pathlib, sys

WT = pathlib.Path(sys.argv[1])
CK2 = WT / 'submodule/Ballanced/Source/CK2'


def patch(path, edits):
    raw = path.read_bytes().decode('utf-8')
    crlf = '\r\n' in raw
    text = raw.replace('\r\n', '\n')
    if 'BehaviorPlan' in text or 'm_PlanGraph' in text:
        sys.exit(f'{path}: already patched')
    for old, new in edits:
        n = text.count(old)
        if n != 1:
            sys.exit(f'{path}: anchor found {n} times:\n{old}')
        text = text.replace(old, new)
    if crlf:
        text = text.replace('\n', '\r\n')
    path.write_bytes(text.encode('utf-8'))
    print('patched', path)


# ---------------------------------------------------------------- CKContext
patch(CK2 / 'include/CKContext.h', [(
    '''    //---------------------------------------------------------------
    // Profiling functions
    void EnableProfiling(CKBOOL enable);''',
    '''    //---------------------------------------------------------------
    // BallanceMMO: the static execution plan (CKBehavior::CheckIOsActivation).
    // 0: every graph scans all of its links (the original), 1: a graph reads
    // only the link sources activated since its last scan, 2: as 1, checked
    // against a full scan every time (mismatches counted, printed to stderr,
    // and the full scan's result used).
    void SetBehaviorPlanMode(int mode) { m_BehaviorPlanMode = mode; }
    int GetBehaviorPlanMode() { return m_BehaviorPlanMode; }
    int m_BehaviorPlanMode;
    int m_PlanBuilds;      // link plans built (a graph's first scan, then after each structure change)
    int m_PlanFallbacks;   // builds that found an IO read by another graph's plan: full scans
    int m_PlanMismatches;  // mode 2: scans where the plan disagreed with the full scan

    //---------------------------------------------------------------
    // Profiling functions
    void EnableProfiling(CKBOOL enable);''')])

patch(CK2 / 'src/CKContext.cpp', [(
    '''CKContext::CKContext(WIN_HANDLE iWin, int iRenderEngine, CKDWORD Flags) : m_DependenciesContext(this) {
''',
    '''CKContext::CKContext(WIN_HANDLE iWin, int iRenderEngine, CKDWORD Flags) : m_DependenciesContext(this) {
    m_BehaviorPlanMode = 0;
    m_PlanBuilds = 0;
    m_PlanFallbacks = 0;
    m_PlanMismatches = 0;
''')])

# ---------------------------------------------------------------- CKBehaviorIO
patch(CK2 / 'include/CKBehaviorIO.h', [(
    '''    void Activate(CKBOOL Active = TRUE)
    {
        if (Active)
            m_ObjectFlags |= CK_BEHAVIORIO_ACTIVE;
        else
            m_ObjectFlags &= ~CK_BEHAVIORIO_ACTIVE;
    }''',
    '''    void Activate(CKBOOL Active = TRUE)
    {
        if (Active)
        {
            if (!(m_ObjectFlags & CK_BEHAVIORIO_ACTIVE))
            {
                m_ObjectFlags |= CK_BEHAVIORIO_ACTIVE;
                if (m_PlanGraph)
                    PlanActivated();
            }
        }
        else
            m_ObjectFlags &= ~CK_BEHAVIORIO_ACTIVE;
    }'''), (
    '''    void SetOldFlags(CKDWORD flags);
    CKDWORD GetOldFlags();

protected:''',
    '''    void SetOldFlags(CKDWORD flags);
    CKDWORD GetOldFlags();

    // BallanceMMO: the static execution plan (CKContext::SetBehaviorPlanMode).
    // While the graph whose links read this IO has a link plan: that graph,
    // this IO's index among the plan's sources, and whether it is in the
    // plan's pending list (every active source is).
    CKBehavior *m_PlanGraph;
    int m_PlanSource;
    CKBOOL m_PlanPending;
    void PlanActivated();

protected:''')])

patch(CK2 / 'src/CKBehaviorIO.cpp', [(
    '''CKBehaviorIO::CKBehaviorIO(CKContext *Context, CKSTRING name) : CKObject(Context, name) {
    m_OwnerBehavior = nullptr;
}

CKBehaviorIO::~CKBehaviorIO() {}''',
    '''CKBehaviorIO::CKBehaviorIO(CKContext *Context, CKSTRING name) : CKObject(Context, name) {
    m_OwnerBehavior = nullptr;
    m_PlanGraph = nullptr;
    m_PlanSource = -1;
    m_PlanPending = FALSE;
}

CKBehaviorIO::~CKBehaviorIO() {
    if (m_PlanGraph)
        m_PlanGraph->PlanInvalidate();
}

// BallanceMMO: an inactive source became active (Activate, a load, a copy):
// into its graph's pending list, once.
void CKBehaviorIO::PlanActivated() {
    if (!m_PlanPending) {
        m_PlanPending = TRUE;
        m_PlanGraph->PlanSourceActivated(this);
    }
}'''), (
    '''void CKBehaviorIO::PreDelete() {
    CKObject::PreDelete();
''',
    '''void CKBehaviorIO::PreDelete() {
    CKObject::PreDelete();

    if (m_PlanGraph)
        m_PlanGraph->PlanInvalidate();
'''), (
    '''    m_ObjectFlags &= ~CK_OBJECT_IOMASK;
    m_ObjectFlags |= o.m_ObjectFlags & CK_OBJECT_IOMASK;

    CKBehaviorIO *io = (CKBehaviorIO *)&o;''',
    '''    m_ObjectFlags &= ~CK_OBJECT_IOMASK;
    m_ObjectFlags |= o.m_ObjectFlags & CK_OBJECT_IOMASK;
    if ((m_ObjectFlags & CK_BEHAVIORIO_ACTIVE) && m_PlanGraph)
        PlanActivated();

    CKBehaviorIO *io = (CKBehaviorIO *)&o;'''), (
    '''    if (flags & 0x100) m_ObjectFlags |= CK_BEHAVIORIO_ACTIVE;
}''',
    '''    if (flags & 0x100) m_ObjectFlags |= CK_BEHAVIORIO_ACTIVE;
    if ((m_ObjectFlags & CK_BEHAVIORIO_ACTIVE) && m_PlanGraph)
        PlanActivated();
}''')])

# ---------------------------------------------------------------- CKBehaviorLink
patch(CK2 / 'include/CKBehaviorLink.h', [(
    '''protected:
    short int m_ActivationDelay;''',
    '''    // BallanceMMO: the graph whose link plan lists this link (its source IO
    // is mapped there); a change of the link drops that plan.
    CKBehavior *m_PlanGraph;

protected:
    short int m_ActivationDelay;''')])

patch(CK2 / 'src/CKBehaviorLink.cpp', [(
    '''    if (m_InIO) {
        m_InIO->m_Links.RemoveObject(this);
    }
    m_InIO = ckbioin;''',
    '''    if (m_PlanGraph)
        m_PlanGraph->PlanInvalidate();
    if (m_InIO) {
        m_InIO->m_Links.RemoveObject(this);
    }
    m_InIO = ckbioin;'''), (
    '''    m_ActivationDelay = 1;
    m_InitialActivationDelay = 1;
}

CKBehaviorLink::~CKBehaviorLink() {}''',
    '''    m_ActivationDelay = 1;
    m_InitialActivationDelay = 1;
    m_PlanGraph = nullptr;
}

CKBehaviorLink::~CKBehaviorLink() {
    if (m_PlanGraph)
        m_PlanGraph->PlanInvalidate();
}'''), (
    '''    CKObject::Load(chunk, file);

    if (m_InIO) {
        m_InIO->m_Links.RemoveObject(this);
    }''',
    '''    CKObject::Load(chunk, file);

    if (m_PlanGraph)
        m_PlanGraph->PlanInvalidate();
    if (m_InIO) {
        m_InIO->m_Links.RemoveObject(this);
    }'''), (
    '''    m_InIO = (CKBehaviorIO *)context.Remap(m_InIO);
    m_OutIO = (CKBehaviorIO *)context.Remap(m_OutIO);''',
    '''    if (m_PlanGraph)
        m_PlanGraph->PlanInvalidate();
    m_InIO = (CKBehaviorIO *)context.Remap(m_InIO);
    m_OutIO = (CKBehaviorIO *)context.Remap(m_OutIO);'''), (
    '''void CKBehaviorLink::PreDelete() {
    CKObject::PreDelete();
''',
    '''void CKBehaviorLink::PreDelete() {
    CKObject::PreDelete();

    if (m_PlanGraph)
        m_PlanGraph->PlanInvalidate();
''')])

# ---------------------------------------------------------------- CKBehavior.h
patch(CK2 / 'include/CKBehavior.h', [(
    '''struct BehaviorGraphData
{''',
    '''struct BehaviorLinkPlan;   // BallanceMMO: CKBehavior.cpp

struct BehaviorGraphData
{'''), (
    '''    CKWORD m_BehaviorIteratorIndex;

    BehaviorGraphData()
    {''',
    '''    CKWORD m_BehaviorIteratorIndex;
    BehaviorLinkPlan *m_LinkPlan;   // BallanceMMO: built by CheckIOsActivation (CKContext::SetBehaviorPlanMode)

    BehaviorGraphData()
    {
        m_LinkPlan = nullptr;'''), (
    '''        m_Links = data.m_Links;
        m_BehaviorIterators = nullptr;''',
    '''        m_Links = data.m_Links;
        m_LinkPlan = nullptr;
        m_BehaviorIterators = nullptr;''')])

# The plan methods: public, next to the friend list's class (inserted after the first "public:" of CKBehavior).
hb = CK2 / 'include/CKBehavior.h'
raw = hb.read_bytes().decode('utf-8')
crlf = '\r\n' in raw
t = raw.replace('\r\n', '\n')
i = t.index('class CKBehavior : public CKSceneObject')
j = t.index('public:', i) + len('public:')
t = t[:j] + '''
    // BallanceMMO: the static execution plan (CKContext::SetBehaviorPlanMode).
    void PlanInvalidate();                           // the graph's link plan is dropped; rebuilt at its next scan
    void PlanSourceActivated(CKBehaviorIO *io);      // a mapped source IO became active
    void PlanLinkTriggered(CKBehaviorLink *link);    // a mapped link got CKBL_OLD_TRIGGERED_THIS_FRAME
''' + t[j:]
if crlf:
    t = t.replace('\n', '\r\n')
hb.write_bytes(t.encode('utf-8'))
print('patched', hb, '(plan methods)')

# ---------------------------------------------------------------- CKBehavior.cpp
PLAN_CODE = r'''
// ---------------------------------------------------------------------------
// BallanceMMO: the static execution plan, link part (CKContext::SetBehaviorPlanMode).
//
// The original CheckIOsActivation walks every link of the graph each time the
// graph executes: it clears CKBL_OLD_TRIGGERED_THIS_FRAME on each, and every
// link whose source IO is active fires (in link order: sources deactivated,
// then targets activated, delayed links queued).  The plan maps each source IO
// to its links' positions; an IO that turns active puts itself in the graph's
// pending list (CKBehaviorIO::Activate, Load, Copy), so a scan visits only
// the pending sources, sorts their links into link order and fires exactly
// those.  The TRIGGERED bits set since the last scan are tracked and cleared,
// so every link's flags end as the full scan leaves them.  Any change to the
// links, their sources or the graph drops the plan (PlanInvalidate) and the
// next scan rebuilds it; an IO already mapped by another graph's plan makes
// this graph scan in full (fallback).
struct BehaviorLinkPlan {
    std::vector<CKBehaviorIO *> sources;      // IOs that are the source of a link of this graph
    std::vector<int> first;                   // per source, its first entry in linkIndex (size sources + 1)
    std::vector<int> linkIndex;               // per source, its links' positions in m_SubBehaviorLinks, ascending
    std::vector<CKBehaviorLink *> links;      // the links carrying m_PlanGraph = this graph
    std::vector<CKBehaviorIO *> pending;      // sources activated since the last scan (every active source)
    std::vector<CKBehaviorLink *> triggered;  // links whose TRIGGERED bit was set since the last scan
    std::vector<CKBehaviorIO *> snapshot;     // scratch
    std::vector<int> fired;                   // scratch
    std::vector<int> expected;                // scratch (mode 2)
    std::vector<CKBehaviorIO *> toDeactivate; // scratch
    std::vector<CKBehaviorIO *> toActivate;   // scratch
    int linkCount = 0;
    bool fallback = false;
};

static void DestroyLinkPlan(BehaviorLinkPlan *&plan) {
    if (!plan)
        return;
    for (CKBehaviorIO *io : plan->sources) {
        io->m_PlanGraph = nullptr;
        io->m_PlanSource = -1;
        io->m_PlanPending = FALSE;
    }
    for (CKBehaviorLink *link : plan->links)
        link->m_PlanGraph = nullptr;
    delete plan;
    plan = nullptr;
}

void CKBehavior::PlanInvalidate() {
    if (m_GraphData)
        DestroyLinkPlan(m_GraphData->m_LinkPlan);
}

void CKBehavior::PlanSourceActivated(CKBehaviorIO *io) {
    if (m_GraphData && m_GraphData->m_LinkPlan)
        m_GraphData->m_LinkPlan->pending.push_back(io);
}

void CKBehavior::PlanLinkTriggered(CKBehaviorLink *link) {
    if (m_GraphData && m_GraphData->m_LinkPlan)
        m_GraphData->m_LinkPlan->triggered.push_back(link);
}

// The bit set on a link outside CheckIOsActivation (FindNextBehaviorsToExecute,
// CheckBehaviorActivity): a planned graph's next scan must clear it.
static inline void SetLinkTriggered(CKBehaviorLink *link) {
    const CKDWORD flags = link->GetOldFlags();
    if (!(flags & CKBL_OLD_TRIGGERED_THIS_FRAME) && link->m_PlanGraph)
        link->m_PlanGraph->PlanLinkTriggered(link);
    link->SetOldFlags(flags | CKBL_OLD_TRIGGERED_THIS_FRAME);
}

static BehaviorLinkPlan *BuildLinkPlan(CKBehavior *graph, BehaviorGraphData *data, CKContext *context) {
    BehaviorLinkPlan *plan = new BehaviorLinkPlan;
    data->m_LinkPlan = plan;
    ++context->m_PlanBuilds;
    XObjectPointerArray &links = data->m_SubBehaviorLinks;
    const int n = links.Size();
    plan->linkCount = n;
    for (int idx = 0; idx < n; ++idx) {
        CKBehaviorLink *link = (CKBehaviorLink *)links[idx];
        if (!link)
            continue;
        CKBehaviorIO *io = link->GetInBehaviorIO();
        if ((link->m_PlanGraph && link->m_PlanGraph != graph) || (io && io->m_PlanGraph && io->m_PlanGraph != graph)) {
            plan->fallback = true;
            ++context->m_PlanFallbacks;
            return plan;
        }
    }
    std::vector<std::vector<int>> perSource;
    for (int idx = 0; idx < n; ++idx) {
        CKBehaviorLink *link = (CKBehaviorLink *)links[idx];
        if (!link)
            continue;
        // As the full scan this build stands in for: every link's bit cleared.
        link->SetOldFlags(link->GetOldFlags() & ~CKBL_OLD_TRIGGERED_THIS_FRAME);
        if (link->m_PlanGraph != graph) {
            link->m_PlanGraph = graph;
            plan->links.push_back(link);
        }
        CKBehaviorIO *io = link->GetInBehaviorIO();
        if (!io)
            continue;
        if (io->m_PlanGraph != graph) {
            io->m_PlanGraph = graph;
            io->m_PlanSource = (int)plan->sources.size();
            io->m_PlanPending = FALSE;
            plan->sources.push_back(io);
            perSource.emplace_back();
        }
        perSource[io->m_PlanSource].push_back(idx);
    }
    plan->first.reserve(perSource.size() + 1);
    for (const std::vector<int> &v : perSource) {
        plan->first.push_back((int)plan->linkIndex.size());
        plan->linkIndex.insert(plan->linkIndex.end(), v.begin(), v.end());
    }
    plan->first.push_back((int)plan->linkIndex.size());
    for (CKBehaviorIO *io : plan->sources) {
        if (io->IsActive()) {
            io->m_PlanPending = TRUE;
            plan->pending.push_back(io);
        }
    }
    return plan;
}
'''

CHECK_OLD = '''void CKBehavior::CheckIOsActivation() {
    if (!m_GraphData)
        return;

    int deactivateCount = 0;
    int activateCount = 0;

    const int linkCount = m_GraphData->m_SubBehaviorLinks.Size();
    if (linkCount > 0) {'''
CHECK_NEW = '''void CKBehavior::CheckIOsActivation() {
    if (!m_GraphData)
        return;

    // BallanceMMO: the plan (CKContext::SetBehaviorPlanMode).
    const int planMode = m_Context->m_BehaviorPlanMode;
    BehaviorLinkPlan *plan = m_GraphData->m_LinkPlan;
    if (planMode) {
        if (plan && plan->linkCount != m_GraphData->m_SubBehaviorLinks.Size()) {
            PlanInvalidate();
            plan = nullptr;
        }
        if (!plan)
            plan = BuildLinkPlan(this, m_GraphData, m_Context);
    } else if (plan) {
        PlanInvalidate();
        plan = nullptr;
    }
    if (plan && !plan->fallback) {
        PlanFire(plan, planMode == 2);
        BuildIteratorStack();
        return;
    }

    int deactivateCount = 0;
    int activateCount = 0;

    const int linkCount = m_GraphData->m_SubBehaviorLinks.Size();
    if (linkCount > 0) {'''

STACK_OLD = '''    m_GraphData->m_BehaviorIteratorIndex = 0;
    const int subBehaviorCount = m_GraphData->m_SubBehaviors.Size();'''
STACK_NEW = '''    BuildIteratorStack();
}

// The stack of active sub-behaviours CheckIOsActivation leaves for Execute
// (m_SubBehaviors[0] on top), and the plan's link phase.
void CKBehavior::BuildIteratorStack() {
    m_GraphData->m_BehaviorIteratorIndex = 0;
    const int subBehaviorCount = m_GraphData->m_SubBehaviors.Size();'''

PLAN_FIRE = r'''
void CKBehavior::PlanFire(BehaviorLinkPlan *plan, CKBOOL check) {
    XObjectPointerArray &links = m_GraphData->m_SubBehaviorLinks;

    // The full scan clears every link's TRIGGERED bit: the ones set since.
    for (CKBehaviorLink *link : plan->triggered)
        link->SetOldFlags(link->GetOldFlags() & ~CKBL_OLD_TRIGGERED_THIS_FRAME);
    plan->triggered.clear();

    // The pending sources still active, their links in link order.
    plan->snapshot.swap(plan->pending);
    plan->fired.clear();
    for (CKBehaviorIO *io : plan->snapshot) {
        io->m_PlanPending = FALSE;
        if (!io->IsActive())
            continue;
        const int s = io->m_PlanSource;
        plan->fired.insert(plan->fired.end(), plan->linkIndex.begin() + plan->first[s],
                           plan->linkIndex.begin() + plan->first[s + 1]);
    }
    plan->snapshot.clear();
    std::sort(plan->fired.begin(), plan->fired.end());

    if (check) {
        plan->expected.clear();
        for (int idx = 0; idx < plan->linkCount; ++idx) {
            CKBehaviorLink *link = (CKBehaviorLink *)links[idx];
            CKBehaviorIO *inIO = link ? link->GetInBehaviorIO() : nullptr;
            if (inIO && inIO->IsActive())
                plan->expected.push_back(idx);
        }
        if (plan->expected != plan->fired) {
            if (++m_Context->m_PlanMismatches <= 20) {
                fprintf(stderr, "ck plan mismatch: graph %s (#%u): plan fires %d link(s), the full scan %d\n",
                        GetName() ? GetName() : "?", (unsigned)GetID(), (int)plan->fired.size(),
                        (int)plan->expected.size());
            }
            // The full scan's result is used, so a miss does not carry on
            // into later frames (its sources are deactivated below).
            plan->fired.swap(plan->expected);
        }
    }

    plan->toDeactivate.clear();
    plan->toActivate.clear();
    for (int idx : plan->fired) {
        ++m_Context->m_Stats.BehaviorLinksParsed;
        CKBehaviorLink *link = (CKBehaviorLink *)links[idx];
        CKBehaviorIO *inIO = link->GetInBehaviorIO();
        plan->toDeactivate.push_back(inIO);

        const int initialDelay = link->GetInitialActivationDelay();
        link->SetOldFlags(link->GetOldFlags() | CKBL_OLD_TRIGGERED_THIS_FRAME);
        plan->triggered.push_back(link);

        if (initialDelay) {
            if (link->GetActivationDelay() == 0)
                link->SetActivationDelay(initialDelay);

            if ((link->GetOldFlags() & CKBL_OLD_IN_DELAYED_LIST) == 0) {
                link->SetOldFlags(link->GetOldFlags() | CKBL_OLD_IN_DELAYED_LIST);
                m_GraphData->m_Links.PushBack(link);
                ++m_Context->m_Stats.BehaviorDelayedLinks;
            }
        } else {
            plan->toActivate.push_back(link->GetOutBehaviorIO());
        }
    }

    for (CKBehaviorIO *io : plan->toDeactivate) {
        if (io)
            io->Activate(FALSE);
    }

    for (CKBehaviorIO *io : plan->toActivate) {
        if (!io)
            continue;

        io->Activate(TRUE);
        if (io->GetType() == CK_BEHAVIORIO_IN) {
            CKBehavior *owner = io->GetOwner();
            if (owner)
                owner->ModifyFlags(CKBEHAVIOR_ACTIVE, 0);
        }
    }
}
'''

cb = CK2 / 'src/CKBehavior.cpp'
patch(cb, [
    ('''static CKBehaviorIO **g_IosToDeactivate = nullptr;''',
     '''#include <algorithm>
#include <vector>

static CKBehaviorIO **g_IosToDeactivate = nullptr;'''),
    ('''CK_CLASSID CKBehavior::m_ClassID = CKCID_BEHAVIOR;

BehaviorGraphData::~BehaviorGraphData()
{''',
     PLAN_CODE + '''
CK_CLASSID CKBehavior::m_ClassID = CKCID_BEHAVIOR;

BehaviorGraphData::~BehaviorGraphData()
{
    DestroyLinkPlan(m_LinkPlan);'''),
    (CHECK_OLD, CHECK_NEW),
    (STACK_OLD, STACK_NEW),
    ('''void CKBehavior::CheckBehaviorActivity() {''', PLAN_FIRE + '''
void CKBehavior::CheckBehaviorActivity() {'''),
    # TRIGGERED set outside the scan: tracked for planned graphs.
    ('''        link->SetOldFlags(link->GetOldFlags() | CKBL_OLD_TRIGGERED_THIS_FRAME);
        link->SetActivationDelay(link->GetActivationDelay() - 1);''',
     '''        SetLinkTriggered(link);
        link->SetActivationDelay(link->GetActivationDelay() - 1);'''),
    ('''            link->SetOldFlags(link->GetOldFlags() | CKBL_OLD_TRIGGERED_THIS_FRAME);

            const int initialDelay = link->GetInitialActivationDelay();
            const CKDWORD oldFlags = link->GetOldFlags();''',
     '''            SetLinkTriggered(link);

            const int initialDelay = link->GetInitialActivationDelay();
            const CKDWORD oldFlags = link->GetOldFlags();'''),
    # Structure changes drop the plan.
    ('''    cbkl->SetOldFlags(cbkl->GetOldFlags() & ~CKBL_OLD_IN_DELAYED_LIST);
    m_GraphData->m_SubBehaviorLinks.AddIfNotHere(cbkl);''',
     '''    PlanInvalidate();
    cbkl->SetOldFlags(cbkl->GetOldFlags() & ~CKBL_OLD_IN_DELAYED_LIST);
    m_GraphData->m_SubBehaviorLinks.AddIfNotHere(cbkl);'''),
    ('''    if (!m_GraphData->m_SubBehaviorLinks.Remove(cbkl))
        return nullptr;''',
     '''    PlanInvalidate();
    if (!m_GraphData->m_SubBehaviorLinks.Remove(cbkl))
        return nullptr;'''),
    ('''    XObjectPointerArray &subBehaviorLinks = m_GraphData->m_SubBehaviorLinks;
    if (pos < 0 || pos >= subBehaviorLinks.Size())
        return nullptr;''',
     '''    PlanInvalidate();
    XObjectPointerArray &subBehaviorLinks = m_GraphData->m_SubBehaviorLinks;
    if (pos < 0 || pos >= subBehaviorLinks.Size())
        return nullptr;'''),
    ('''CKERROR CKBehavior::Load(CKStateChunk *chunk, CKFile *file) {
    if (!chunk)
        return CKERR_INVALIDPARAMETER;
''',
     '''CKERROR CKBehavior::Load(CKStateChunk *chunk, CKFile *file) {
    if (!chunk)
        return CKERR_INVALIDPARAMETER;
    PlanInvalidate();
'''),
    ('''void CKBehavior::PostLoad() {
''',
     '''void CKBehavior::PostLoad() {
    PlanInvalidate();
'''),
    ('''    CKBehavior *src = (CKBehavior *) &o;
    if (!src)
        return CKERR_INVALIDPARAMETER;
''',
     '''    CKBehavior *src = (CKBehavior *) &o;
    if (!src)
        return CKERR_INVALIDPARAMETER;
    PlanInvalidate();
'''),
])

# private helpers declared in the header (after the public plan methods)
raw = hb.read_bytes().decode('utf-8')
crlf = '\r\n' in raw
t = raw.replace('\r\n', '\n')
anchor = '    void PlanLinkTriggered(CKBehaviorLink *link);    // a mapped link got CKBL_OLD_TRIGGERED_THIS_FRAME\n'
assert t.count(anchor) == 1
t = t.replace(anchor, anchor + '''    void PlanFire(BehaviorLinkPlan *plan, CKBOOL check);   // CheckIOsActivation's link phase from the plan
    void BuildIteratorStack();                           // CheckIOsActivation's stack of active sub-behaviours
''')
if crlf:
    t = t.replace('\n', '\r\n')
hb.write_bytes(t.encode('utf-8'))
print('patched', hb, '(helpers)')

# ---------------------------------------------------------------- BallanceMMO headless engine
he = WT / 'BallanceMMOServer/sim/headless_engine.cpp'
patch(he, [(
    '''#include <cstring>
#include <fstream>''',
    '''#include <cstdlib>
#include <cstring>
#include <fstream>'''), (
    '''        CKContext* context = engine->context_;
        context->SetVirtoolsVersion(CK_VIRTOOLS_DEV, 0x2000043);''',
    '''        CKContext* context = engine->context_;
        // The CK static execution plan (CKContext::SetBehaviorPlanMode): on
        // unless BMMO_CK_PLAN says 0 (the original full link scans) or 2 (the
        // plan checked against a full scan, a summary at the engine's end).
        {
            const char* mode = std::getenv("BMMO_CK_PLAN");
            context->SetBehaviorPlanMode(mode && *mode ? std::atoi(mode) : 1);
        }
        context->SetVirtoolsVersion(CK_VIRTOOLS_DEV, 0x2000043);'''), (
    '''    headless_engine::~headless_engine() {
        if (context_) {''',
    '''    headless_engine::~headless_engine() {
        if (context_ && context_->GetBehaviorPlanMode() == 2)
            std::fprintf(stderr, "ck plan: builds=%d fallbacks=%d mismatches=%d\\n", context_->m_PlanBuilds,
                         context_->m_PlanFallbacks, context_->m_PlanMismatches);
        if (context_) {''')])
