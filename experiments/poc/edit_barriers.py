# One-off: adds mode 5 (barriers instead of per-frame checks) to poc/part_energy.cpp and puts the
# members a steady frame touches at the start of the object.
import io

p = 'D:/repos/ck-engine-perf/poc/part_energy.cpp'
s = io.open(p, encoding='utf-8', newline='').read()


def rep(a, b):
    global s
    assert s.count(a) == 1, (s.count(a), a[:80])
    s = s.replace(a, b)


# ---- member layout ----
rep('''struct EnergyRootNative : BehaviorNative {
    enum { kSteps = 5, kSteady = 7 };
    BehaviorLinkPlan *plan = nullptr;
''', '''struct EnergyRootNative : BehaviorNative {
    enum { kSteps = 5, kSteady = 7 };
    // ---- compact frames (m_NativeMode 3 and up) ----
    // What a steady frame touches comes first: the object's first cache line.
    //
    // `owned`: the last frame was a compiled steady or point frame, so the
    // whole state of both graphs is the steady image except what a compact
    // frame writes, and nothing outside wrote to it since (Touched, messages).
    bool owned = false;
    bool execOwned = false;   // the steady blocks' EXECUTEDLASTFRAME stays set, unlisted (not kOptExecListed)
    bool imageValid = false;
    bool watching = false;    // mode 5: told about messages and array layout changes (Touched) instead of looking
    int pattern = 0;          // Timer links carrying TRIGGERED: 0 steady, 1 a point taken, 2 due at zero points
    int sinceEnter = 0;
    // ---- kept values (m_NativeMode 4) ----
    // What a steady frame computes stays here; the parameters get it in Flush,
    // which runs before anything else can read them: the interpreter
    // (Release), a point frame, an observer (CKBehavior::NativeObserve).
    struct Kept {
        bool on = false;       // steady frames keep their values (mode 4, only this graph reads those parameters)
        bool dirty = false;    // elapsed, res and sample are newer than the parameters
        float nextTick = 0.0f; // verifyTime's value (only the point path writes it)
        float elapsed = 0.0f, res = 0.0f;
        int sample = 0;
    } kept;
    TTTimeManagerLayout *tm = nullptr;
    CKUINTPTR *cellPtr = nullptr;   // mode 5: the points cell (the array tells when its rows or columns change)
    CKContext *ctx = nullptr;
    CKBeObject *owner = nullptr;
    CKDataArray *array = nullptr;
    int row = 0, col = 0;
    CKBehavior *rootGraph = nullptr;

    BehaviorLinkPlan *plan = nullptr;
''')
rep('''    // ---- compact frames (m_NativeMode 3) ----
    // `owned`: the last frame was a compiled steady or point frame, so the
    // whole state of both graphs is the steady image except what a compact
    // frame writes, and nothing outside wrote to it since (Touched, messages).
    bool owned = false;
    bool execOwned = false;   // the steady blocks' EXECUTEDLASTFRAME stays set, unlisted (not kOptExecListed)
    bool imageValid = false;
    int pattern = 0;          // Timer links carrying TRIGGERED: 0 steady, 1 a point taken, 2 due at zero points
    int sinceEnter = 0;
    unsigned long long image = 0;
    CKContext *ctx = nullptr;
    CKBeObject *owner = nullptr;
    TTTimeManagerLayout *tm = nullptr;
    EnergyTimerNative *tn = nullptr;
    CKDataArray *array = nullptr;
    int row = 0, col = 0;
    // ---- kept values (m_NativeMode 4) ----
    // What a steady frame computes stays here; the parameters get it in Flush,
    // which runs before anything else can read them: the interpreter
    // (Release), a point frame, an observer (CKBehavior::NativeObserve).
    struct Kept {
        bool on = false;       // steady frames keep their values (mode 4, only this graph reads those parameters)
        bool dirty = false;    // elapsed, res and sample are newer than the parameters
        float nextTick = 0.0f; // verifyTime's value (only the point path writes it)
        float elapsed = 0.0f, res = 0.0f;
        int sample = 0;
    } kept;
    int readers = 0;           // 0 not looked yet, 1 only this graph uses the kept parameters, -1 something else does
''', '''    // ---- the rest of the compact frames' state ----
    unsigned long long image = 0;
    EnergyTimerNative *tn = nullptr;
    int readers = 0;           // 0 not looked yet, 1 only this graph uses the kept parameters, -1 something else does
''')

# destructor: stop watching
rep('''    static EnergyRootNative *Bind(CKBehavior *root) {
        BehaviorLinkPlan *plan = UsablePlan(root);
''', '''    ~EnergyRootNative() override {
        if (watching && array->NativeWatcher() == rootGraph)
            array->NativeWatch(nullptr);
    }

    static EnergyRootNative *Bind(CKBehavior *root) {
        BehaviorLinkPlan *plan = UsablePlan(root);
''')

# Enter: start watching
rep('''        owned = true;
        execOwned = false;
        pattern = 0;
        sinceEnter = 0;
        imageValid = false;
''', '''        owned = true;
        execOwned = false;
        pattern = 0;
        sinceEnter = 0;
        imageValid = false;
        rootGraph = root;
        watching = false;
        if (kept.on && ctx->m_NativeMode >= 5 && !array->NativeWatcher()) {
            // From here a message to the owner (CKBeObject::AddLastFrameMessage)
            // or a change of the array's rows or columns
            // (CKDataArray::NativeLayoutChanged) ends the ownership itself.
            array->NativeWatch(root);
            cellPtr = array->GetElement(row, col);
            watching = true;
        }
''')

# Release: stop watching
rep('''    void Release() {
        Flush();
        owned = false;
''', '''    void Release() {
        Flush();
        owned = false;
        if (watching) {
            if (array->NativeWatcher() == rootGraph)
                array->NativeWatch(nullptr);
            watching = false;
        }
''')

# RunKept: barriers instead of looking
rep('''        // Decide, writing nothing.
        if (owner->GetLastFrameMessageCount())
            return Leave();
        if (ctx->m_NativeExitEvery && ++sinceEnter >= ctx->m_NativeExitEvery)
            return Leave();
        if (ctx->m_NativeOpt & kOptVerify) {
            Verify(root);
            if (delta != ctx->m_BehaviorContext.DeltaTime)
                ++ctx->m_NativeStat[kStatViolation];
        }
        CKUINTPTR *cell = array->GetElement(row, col);
        if (!cell)
            return Leave();
        const float elapsed = tm->m_Time + delta;      // TT_Timer
''', '''        // Decide, writing nothing.
        if (ctx->m_NativeExitEvery && ++sinceEnter >= ctx->m_NativeExitEvery)
            return Leave();
        CKUINTPTR *cell = cellPtr;
        if (!watching) {
            if (owner->GetLastFrameMessageCount())
                return Leave();
            cell = array->GetElement(row, col);
            if (!cell)
                return Leave();
        }
        if (ctx->m_NativeOpt & kOptVerify) {
            Verify(root);
            if (delta != ctx->m_BehaviorContext.DeltaTime)
                ++ctx->m_NativeStat[kStatViolation];
            if (watching && (owner->GetLastFrameMessageCount() || array->GetElement(row, col) != cellPtr))
                ++ctx->m_NativeStat[kStatViolation];
        }
        const float elapsed = tm->m_Time + delta;      // TT_Timer
''')
io.open(p, 'w', encoding='utf-8', newline='').write(s)
print('ok')
