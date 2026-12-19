# Compact frames of Gameplay_Energy (m_NativeMode 3) on top of the tier-2 prototype tree.
# Assembles src/CKBehaviorNative.cpp from poc/part_head.cpp + poc/part_energy.cpp and patches
# CKBehavior, CKBehaviorPlan.h, CKContext, CKMessageManager and the headless engine.
import io, sys

CK2 = 'D:/repos/BallanceMMO-strip/submodule/Ballanced/Source/CK2/'
PERF = 'D:/repos/ck-engine-perf/'


def read(p):
    return io.open(p, encoding='utf-8', newline='').read()


def write(p, s):
    try:
        if read(p) == s:
            return   # unchanged: keep the file's time, the build skips it
    except IOError:
        pass
    io.open(p, 'w', encoding='utf-8', newline='').write(s)


def patch(path, pairs):
    s = read(path)
    nl = '\r\n' if '\r\n' in s else '\n'
    for a, b in pairs:
        a = a.replace('\n', nl)
        b = b.replace('\n', nl)
        added = [l for l in b.split(nl) if l.strip() and l not in a.split(nl)]
        if added and all(l in s for l in added):
            continue   # applied already (later patches may have changed the lines around)
        assert s.count(a) == 1, (path, s.count(a), a[:70])
        s = s.replace(a, b)
    write(path, s)


# ---- the native file ----
head = read(PERF + 'poc/part_head.cpp').replace('\r\n', '\n')
head = head.replace('#include "CKParameterManager.h"\n', '#include "CKParameterManager.h"\n#include "CKBaseManager.h"\n')
head = head.replace('const CKGUID kTestGuid(0x17d66d26, 0x726b7dec);\n',
                    'const CKGUID kTestGuid(0x17d66d26, 0x726b7dec);\n'
                    'const CKGUID kSetCellGuid(0x30ed1c6d, 0x4a3b7067);\n\n'
                    '// CKContext::m_NativeStat\n'
                    'enum NativeStat {\n'
                    '    kStatCompact,     // compact frames run\n'
                    '    kStatDeduct,      // ... that took a point (or found none left)\n'
                    '    kStatEnter,       // steady frames after which compact frames started\n'
                    '    kStatLeave,       // compact frames that went to the interpreter instead\n'
                    '    kStatViolation,   // kOptVerify: state changed under a compact frame\n'
                    '    kStatGuardFail,   // kOptGuard / kOptParamApi: an added-back check failed\n'
                    '    kStatTouched,     // released by a change from outside (CKBehavior::NativeTouch)\n'
                    '    kStatFallback,    // tier 2: an inline block called its own function\n'
                    '};\n\n'
                    '// An inline block on a path it was not written for: its own function.\n'
                    'int Fallback(CKBehavior *graph, CKBehavior *beh) {\n'
                    '    ++graph->GetCKContext()->m_NativeStat[kStatFallback];\n'
                    '    return graph->NativeCallFunction(beh);\n'
                    '}\n')
assert head.count('return graph->NativeCallFunction(beh);') == 7, head.count('return graph->NativeCallFunction(beh);')
parts = head.split('int Fallback(CKBehavior *graph, CKBehavior *beh) {')
tail = parts[1].split('}\n', 1)
body = tail[1].replace('return graph->NativeCallFunction(beh);', 'return Fallback(graph, beh);')
head = parts[0] + 'int Fallback(CKBehavior *graph, CKBehavior *beh) {' + tail[0] + '}\n' + body
energy = read(PERF + 'poc/part_energy.cpp').replace('\r\n', '\n')
write(CK2 + 'src/CKBehaviorNative.cpp', head + energy)

# ---- CKBehaviorPlan.h ----
patch(CK2 + 'src/CKBehaviorPlan.h', [(
    '''    virtual BehaviorNative *BindChild(CKBehavior *child) { return nullptr; }
''', '''    virtual BehaviorNative *BindChild(CKBehavior *child) { return nullptr; }
    // Something outside a compiled frame changed the state or the structure
    // of this graph or of a behaviour below it (CKBehavior::NativeTouch).
    virtual void Touched(CKBehavior *graph) {}
''')])
patch(CK2 + 'src/CKBehaviorPlan.h', [(
    '''    virtual void Touched(CKBehavior *graph) {}
''', '''    virtual void Touched(CKBehavior *graph) {}
    // Something is about to read the graph's state through the interpreter's
    // objects (a capture, a dump): bring them up to date (CKBehavior::NativeObserve).
    virtual void Observe(CKBehavior *graph) {}
''')])

# ---- CKBehavior.h ----
patch(CK2 + 'include/CKBehavior.h', [(
    '''    void NativeEndOne(CKBehaviorLink *link);                  // CheckBehaviorActivity: only `link` queued, delay 1
''', '''    void NativeEndOne(CKBehaviorLink *link);                  // CheckBehaviorActivity: only `link` queued, delay 1
    // Compact frames (m_NativeMode 3).
    static BehaviorNative *NativeOf(CKBehavior *graph);       // the graph's compiled frame
    void NativeTouch();                                       // changed from outside: tell the compiled frames above
    void NativeMarkExecuted(CKBOOL listed);                   // EXECUTEDLASTFRAME as Execute sets it (listed: PreProcess clears it)
    void NativeClearExecuted();
    static void NativeSetLinkTriggered(CKBehaviorLink *link, CKBOOL on);   // the bit alone (the caller keeps the plan's list)
    unsigned long long NativeImageHash();                     // DIAG: the graph's state without EXECUTEDLASTFRAME
''')])
patch(CK2 + 'include/CKBehavior.h', [(
    '''    void NativeTouch();                                       // changed from outside: tell the compiled frames above
''', '''    void NativeTouch();                                       // changed from outside: tell the compiled frames above
    void NativeObserve();                                     // about to be read from outside: values a compiled frame kept go back
''')])

# ---- CKBehavior.cpp ----
patch(CK2 + 'src/CKBehavior.cpp', [
    ('''FILE *g_diagDump = nullptr;
''', '''FILE *g_diagDump = nullptr;
CKDWORD g_diagFlagMask = 0xFFFFFFFF;
'''),
    ('''    d.Mix(GetID()); d.Mix(m_Flags);
''', '''    d.Mix(GetID()); d.Mix(m_Flags & g_diagFlagMask);
'''),
    ('''void CKBehavior::PlanInvalidate() {
    if (m_GraphData)
        DestroyLinkPlan(m_GraphData->m_LinkPlan);
    NativeDrop();
}
''', '''void CKBehavior::PlanInvalidate() {
    NativeTouch();
    if (m_GraphData)
        DestroyLinkPlan(m_GraphData->m_LinkPlan);
    NativeDrop();
}
'''),
    ('''void CKBehavior::Activate(CKBOOL Active, CKBOOL breset) {
    if (breset || m_Flags == CKBEHAVIOR_NONE)
''', '''void CKBehavior::Activate(CKBOOL Active, CKBOOL breset) {
    NativeTouch();
    if (breset || m_Flags == CKBEHAVIOR_NONE)
'''),
    ('''void CKBehavior::Reset() {
    if (m_GraphData) {
''', '''void CKBehavior::Reset() {
    if (m_GraphData && m_GraphData->m_Native)
        m_GraphData->m_Native->Touched(this);
    if (m_GraphData) {
'''),
    ('''// ---- Tier 2 helpers ----------------------------------------------------------
''', '''// ---- Compact frames ----------------------------------------------------------

BehaviorNative *CKBehavior::NativeOf(CKBehavior *graph) {
    return graph && graph->m_GraphData ? graph->m_GraphData->m_Native : nullptr;
}

void CKBehavior::NativeTouch() {
    if (m_Context->m_NativeMode < 3)
        return;
    for (CKBehavior *beh = this; beh; beh = beh->GetParent())
        if (beh->m_GraphData && beh->m_GraphData->m_Native)
            beh->m_GraphData->m_Native->Touched(beh);
}

void CKBehavior::NativeMarkExecuted(CKBOOL listed) {
    if (m_Flags & CKBEHAVIOR_EXECUTEDLASTFRAME)
        return;
    m_Flags |= CKBEHAVIOR_EXECUTEDLASTFRAME;
    if (listed)
        m_Context->GetBehaviorManager()->m_Behaviors.PushBack(this);
}

void CKBehavior::NativeClearExecuted() {
    m_Flags &= ~CKBEHAVIOR_EXECUTEDLASTFRAME;
}

void CKBehavior::NativeSetLinkTriggered(CKBehaviorLink *link, CKBOOL on) {
    const CKDWORD flags = link->GetOldFlags() & ~(CKDWORD)CKBL_OLD_TRIGGERED_THIS_FRAME;
    link->SetOldFlags(on ? flags | CKBL_OLD_TRIGGERED_THIS_FRAME : flags);
}

// DIAG ONLY
unsigned long long CKBehavior::NativeImageHash() {
    DiagHash d;
    g_diagFlagMask = ~(CKDWORD)CKBEHAVIOR_EXECUTEDLASTFRAME;
    DiagHashState(&d);
    g_diagFlagMask = 0xFFFFFFFF;
    return d.h;
}

// ---- Tier 2 helpers ----------------------------------------------------------
'''),
])

patch(CK2 + 'src/CKBehavior.cpp', [
    ('''void CKBehavior::NativeMarkExecuted(CKBOOL listed) {
''', '''void CKBehavior::NativeObserve() {
    if (m_GraphData && m_GraphData->m_Native)
        m_GraphData->m_Native->Observe(this);
}

void CKBehavior::NativeMarkExecuted(CKBOOL listed) {
'''),
    ('''    DiagHash d;
    g_diagFlagMask = ~(CKDWORD)CKBEHAVIOR_EXECUTEDLASTFRAME;
''', '''    NativeObserve();
    DiagHash d;
    g_diagFlagMask = ~(CKDWORD)CKBEHAVIOR_EXECUTEDLASTFRAME;
'''),
    ('''    if (!out) return;
    DiagHash d;
''', '''    if (!out) return;
    static long long every = 0;   // BMMO_DIAG_STATE_HASH_EVERY: only every Nth call is observed and hashed
    if (!every) { const char *e = std::getenv("BMMO_DIAG_STATE_HASH_EVERY"); every = e && atoll(e) > 0 ? atoll(e) : 1; }
    if (call % every) return;
    root->NativeObserve();
    DiagHash d;
'''),
])

# ---- CKContext ----
patch(CK2 + 'include/CKContext.h', [(
    '''    int m_NativeDeopts;    // ... handed to the interpreter in the middle
''', '''    int m_NativeDeopts;    // ... handed to the interpreter in the middle
    int m_NativeOpt;       // compact frames: work added back + self-check (CKBehaviorNative.cpp NativeOpt)
    int m_NativeExitEvery; // compact frames: leave to the interpreter every N frames (test of re-entry)
    long long m_NativeStat[8];
''')])
patch(CK2 + 'src/CKContext.cpp', [(
    '''    m_NativeDeopts = 0;
''', '''    m_NativeDeopts = 0;
    m_NativeOpt = 0;
    m_NativeExitEvery = 0;
    for (long long &stat : m_NativeStat)
        stat = 0;
''')])

# ---- CKMessageManager: a waiting behaviour woken by a message ----
patch(CK2 + 'src/CKMessageManager.cpp', [(
    '''                        // Activate the behavior output if specified
                        if (it->m_Output) {
''', '''                        // BallanceMMO: a compiled frame above this block no longer owns its state.
                        if (it->m_Behavior)
                            it->m_Behavior->NativeTouch();

                        // Activate the behavior output if specified
                        if (it->m_Output) {
''')])

# ---- headless engine ----
HE = 'D:/repos/BallanceMMO-strip/BallanceMMOServer/sim/headless_engine.cpp'
s = read(HE)
nl = '\r\n' if '\r\n' in s else '\n'
a = '            context->m_NativeMode = native && *native ? std::atoi(native) : 0;' + nl
assert s.count(a) == 1
if 'BMMO_CK_NATIVE_OPT' not in s:
    s = s.replace(a, a +
                  '            if (const char* opt = std::getenv("BMMO_CK_NATIVE_OPT")) context->m_NativeOpt = std::atoi(opt);' + nl +
                  '            if (const char* every = std::getenv("BMMO_CK_NATIVE_EXIT_EVERY")) context->m_NativeExitEvery = std::atoi(every);   // DIAG ONLY' + nl)
    i = s.index('std::fprintf(stderr, "ck native: mode=')
    j = s.index(';', s.index('m_NativeDeopts', i)) + 1
    stmt = s[i:j]
    extra = (nl + '        if (context_ && context_->m_NativeMode >= 3) {' + nl +
             '            const long long* st = context_->m_NativeStat;' + nl +
             '            std::fprintf(stderr, "ck compact: opt=%d compact=%lld deducts=%lld enters=%lld leaves=%lld violations=%lld guardfails=%lld touched=%lld fallbacks=%lld\\n",' + nl +
             '                         context_->m_NativeOpt, st[0], st[1], st[2], st[3], st[4], st[5], st[6], st[7]);' + nl +
             '        }' + nl +
             '        if (context_ && context_->m_DiagTimedName) {   // DIAG ONLY: what one timer pair costs' + nl +
             '            unsigned long long best = ~0ull, sum = 0;' + nl +
             '            for (int k = 0; k < 100000; ++k) {' + nl +
             '                const unsigned long long t0 = __rdtsc();' + nl +
             '                const unsigned long long t1 = __rdtsc();' + nl +
             '                sum += t1 - t0;' + nl +
             '                if (t1 - t0 < best) best = t1 - t0;' + nl +
             '            }' + nl +
             '            std::fprintf(stderr, "diag tsc pair: min=%llu avg=%.1f\\n", best, (double)sum / 100000.0);' + nl +
             '        }')
    s = s[:j] + extra + s[j:]
    if '#include <intrin.h>' not in s:
        k = s.index('#include')
        s = s[:k] + '#if defined(_MSC_VER)' + nl + '#include <intrin.h>' + nl + '#endif' + nl + s[k:]
    write(HE, s)
# ---- barriers (m_NativeMode 5): messages to an object, an array's rows and columns ----
patch(CK2 + 'src/CKBeObject.cpp', [(
    """CKERROR CKBeObject::AddLastFrameMessage(CKMessage *msg) {
    if (!msg) return CKERR_INVALIDPARAMETER;
""", """CKERROR CKBeObject::AddLastFrameMessage(CKMessage *msg) {
    if (!msg) return CKERR_INVALIDPARAMETER;
    // BallanceMMO: the object's compiled scripts took "no message" for granted.
    if (m_Context->m_NativeMode >= 3 && m_ScriptArray)
        for (int i = 0; i < m_ScriptArray->Size(); ++i)
            if (CKBehavior *script = (CKBehavior *)(*m_ScriptArray)[i])
                script->NativeTouch();
""")])
patch(CK2 + 'include/CKDataArray.h', [
    ("""    DLL_EXPORT CKDataRow *InsertRow(int n = -1);
""", """    DLL_EXPORT CKDataRow *InsertRow(int n = -1);
    // BallanceMMO: a compiled frame keeps a pointer to one of this array's
    // cells (CKBehaviorNative.cpp); every change of the rows or the columns
    // tells it first (one watcher: the script's root graph).
    CKBehavior *NativeWatcher() const { return m_NativeWatcher; }
    void NativeWatch(CKBehavior *graph) { m_NativeWatcher = graph; }
    void NativeLayoutChanged();
"""),
    ("""    CKBOOL m_Order;
""", """    CKBOOL m_Order;
    CKBehavior *m_NativeWatcher;   // BallanceMMO
"""),
])
s2 = read(CK2 + 'src/CKDataArray.cpp')
nl2 = '\r\n' if '\r\n' in s2 else '\n'
if 'NativeLayoutChanged' not in s2:
    import re
    a = 'CKDataArray::CKDataArray(CKContext *Context, CKSTRING Name) : CKBeObject(Context, Name) {' + nl2
    assert s2.count(a) == 1
    s2 = s2.replace(a, 'void CKDataArray::NativeLayoutChanged() {' + nl2 +
                    '    if (!m_NativeWatcher)' + nl2 + '        return;' + nl2 +
                    '    CKBehavior *watcher = m_NativeWatcher;' + nl2 +
                    '    m_NativeWatcher = nullptr;' + nl2 +
                    '    watcher->NativeTouch();' + nl2 + '}' + nl2 + nl2 + a + '    m_NativeWatcher = nullptr;' + nl2)
    names = ['InsertColumn', 'MoveColumn', 'RemoveColumn', 'SetColumnType', 'InsertRow', 'RemoveRow', 'MoveRow', 'SwapRows',
             'Clear', 'DataDelete', 'Sort', 'Unique', 'RandomShuffle', 'Reverse', 'Load', 'Copy', 'LoadElements']
    for name in names:
        m = re.findall(r'^[A-Za-z_][^\n;]*\bCKDataArray::' + name + r'\([^\n;]*\) \{\r?\n', s2, flags=re.M)
        assert len(m) == 1, (name, len(m))
        s2 = s2.replace(m[0], m[0] + '    NativeLayoutChanged();   // BallanceMMO' + nl2)
    if '#include "CKBehavior.h"' not in s2:
        k = s2.index('#include')
        s2 = s2[:k] + '#include "CKBehavior.h"' + nl2 + s2[k:]
    write(CK2 + 'src/CKDataArray.cpp', s2)

# ---- DIAG: the timed root's compact frames apart ----
patch(CK2 + 'include/CKContext.h', [(
    """    long long m_DiagTimedCalls;
""", """    long long m_DiagTimedCalls;
    unsigned long long m_DiagTimedCompactCycles;
    long long m_DiagTimedCompactCalls;
""")])
patch(CK2 + 'src/CKContext.cpp', [(
    """    m_DiagTimedCalls = 0;
""", """    m_DiagTimedCalls = 0;
    m_DiagTimedCompactCycles = 0;
    m_DiagTimedCompactCalls = 0;
""")])
patch(CK2 + 'src/CKBehavior.cpp', [
    ("""        const unsigned long long diagT0 = diagTimed ? __rdtsc() : 0;
""", """        const long long diagCompact0 = m_Context->m_NativeStat[0];
        const unsigned long long diagT0 = diagTimed ? __rdtsc() : 0;
"""),
    ("""            m_Context->m_DiagTimedCycles += __rdtsc() - diagT0;
""", """            const unsigned long long diagSpent = __rdtsc() - diagT0;
            m_Context->m_DiagTimedCycles += diagSpent;
            if (m_Context->m_NativeStat[0] != diagCompact0) {
                m_Context->m_DiagTimedCompactCycles += diagSpent;
                ++m_Context->m_DiagTimedCompactCalls;
            }
"""),
])
s3 = read(HE)
nl3 = '\r\n' if '\r\n' in s3 else '\n'
if 'diag root compact' not in s3:
    k = s3.index('        if (context_ && context_->m_DiagTimedName) {   // DIAG ONLY: what one timer pair costs')
    s3 = (s3[:k] + '        if (context_ && context_->m_DiagTimedCompactCalls)   // DIAG ONLY' + nl3 +
          '            std::fprintf(stderr, "diag root compact: calls=%lld per_call=%.1f other_calls=%lld other_per_call=%.1f\\n",' + nl3 +
          '                         context_->m_DiagTimedCompactCalls, (double)context_->m_DiagTimedCompactCycles / (double)context_->m_DiagTimedCompactCalls,' + nl3 +
          '                         context_->m_DiagTimedCalls - context_->m_DiagTimedCompactCalls,' + nl3 +
          '                         (double)(context_->m_DiagTimedCycles - context_->m_DiagTimedCompactCycles) /' + nl3 +
          '                             (double)(context_->m_DiagTimedCalls - context_->m_DiagTimedCompactCalls > 0 ? context_->m_DiagTimedCalls - context_->m_DiagTimedCompactCalls : 1));' + nl3 + s3[k:])
    write(HE, s3)

# ---- mode 6: the root behaviour points straight at its compiled frame ----
patch(CK2 + 'include/CKBehavior.h', [
    ("""    BehaviorGraphData *m_GraphData;
    BehaviorBlockData *m_BlockData;
""", """    BehaviorGraphData *m_GraphData;
    BehaviorNative *m_NativeHot;   // BallanceMMO: the compiled frame that owns the graph's state now (mode 6), else null
    BehaviorBlockData *m_BlockData;
"""),
    ("""    void NativeObserve();                                     // about to be read from outside: values a compiled frame kept go back
""", """    void NativeObserve();                                     // about to be read from outside: values a compiled frame kept go back
    void NativeSetHot(BehaviorNative *native) { m_NativeHot = native; }   // Execute tries it first, without the graph data
"""),
])
patch(CK2 + 'src/CKBehavior.cpp', [
    ("""    m_GraphData = nullptr;
    m_BlockData = new BehaviorBlockData();
""", """    m_GraphData = nullptr;
    m_NativeHot = nullptr;
    m_BlockData = new BehaviorBlockData();
"""),
    ("""void CKBehavior::NativeDrop() {
    if (!m_GraphData)
        return;
""", """void CKBehavior::NativeDrop() {
    m_NativeHot = nullptr;
    if (!m_GraphData)
        return;
"""),
    ("""        if (!(m_Context->m_NativeMode && NativeRun(delta))) {
            CheckIOsActivation();
""", """        if (m_NativeHot && m_NativeHot->Run(this, delta)) {
            // BallanceMMO: the compiled frame that owns the graph's state ran (mode 6).
        } else if (!(m_Context->m_NativeMode && NativeRun(delta))) {
            CheckIOsActivation();
"""),
])

# ---- DIAG: the steady frame's reads again, warm (BMMO_DIAG_NATIVE_REPEAT) ----
patch(CK2 + 'src/CKBehaviorPlan.h', [(
    """    virtual void Observe(CKBehavior *graph) {}
""", """    virtual void Observe(CKBehavior *graph) {}
    // DIAG ONLY: the reads and arithmetic of the frame that just ran, again.
    virtual void Peek(CKBehavior *graph, float delta) {}
""")])
patch(CK2 + 'include/CKContext.h', [(
    """    long long m_DiagTimedCompactCalls;
""", """    long long m_DiagTimedCompactCalls;
    int m_DiagRepeat;
    unsigned long long m_DiagRepeatCycles;
""")])
patch(CK2 + 'src/CKContext.cpp', [(
    """    m_DiagTimedCompactCalls = 0;
""", """    m_DiagTimedCompactCalls = 0;
    m_DiagRepeat = 0;
    m_DiagRepeatCycles = 0;
""")])
patch(CK2 + 'src/CKBehavior.cpp', [(
    """                m_Context->m_DiagTimedCompactCycles += diagSpent;
                ++m_Context->m_DiagTimedCompactCalls;
""", """                m_Context->m_DiagTimedCompactCycles += diagSpent;
                ++m_Context->m_DiagTimedCompactCalls;
                if (m_Context->m_DiagRepeat && m_GraphData && m_GraphData->m_Native) {
                    const unsigned long long diagR0 = __rdtsc();
                    m_GraphData->m_Native->Peek(this, delta);
                    m_Context->m_DiagRepeatCycles += __rdtsc() - diagR0;
                }
""")])
s4 = read(HE)
nl4 = '\r\n' if '\r\n' in s4 else '\n'
if 'BMMO_DIAG_NATIVE_REPEAT' not in s4:
    a4 = '            context->m_DiagTimedName = std::getenv("BMMO_DIAG_TIME_ROOT");   // DIAG ONLY' + nl4
    assert s4.count(a4) == 1
    s4 = s4.replace(a4, a4 + '            context->m_DiagRepeat = std::getenv("BMMO_DIAG_NATIVE_REPEAT") ? 1 : 0;   // DIAG ONLY' + nl4)
    k = s4.index('        if (context_ && context_->m_DiagTimedName) {   // DIAG ONLY: what one timer pair costs')
    s4 = (s4[:k] + '        if (context_ && context_->m_DiagRepeat && context_->m_DiagTimedCompactCalls)   // DIAG ONLY' + nl4 +
          '            std::fprintf(stderr, "diag repeat: per_call=%.1f\\n", (double)context_->m_DiagRepeatCycles / (double)context_->m_DiagTimedCompactCalls);' + nl4 + s4[k:])
    write(HE, s4)

# ---- DIAG experiment (mode 7): the manager reads the compiled frames' lines when the script phase starts ----
patch(CK2 + 'include/CKContext.h', [(
    """    int m_DiagRepeat;
""", """    int m_DiagRepeat;
    const void *m_NativeEarly[8];
    int m_NativeEarlyCount;
""")])
patch(CK2 + 'src/CKContext.cpp', [(
    """    m_DiagRepeat = 0;
""", """    m_DiagRepeat = 0;
    m_NativeEarlyCount = 0;
""")])
patch(CK2 + 'src/CKBehaviorManager.cpp', [(
    """    // Update object activation states
    ManageObjectsActivity();

""", """    // Update object activation states
    ManageObjectsActivity();

    // BallanceMMO DIAG experiment (m_NativeMode 7): the lines the compiled
    // frames will read, asked for now so they are loaded when the frames run.
    for (int i = 0; i < m_Context->m_NativeEarlyCount; ++i) {
        static volatile unsigned char sink;
        sink = *(const volatile unsigned char *)m_Context->m_NativeEarly[i];
    }

""")])

print('ok')
