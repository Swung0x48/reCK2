# One-off: adds the kept-values frame (m_NativeMode 4) to poc/part_energy.cpp.
import io

p = 'D:/repos/ck-engine-perf/poc/part_energy.cpp'
s = io.open(p, encoding='utf-8', newline='').read()


def rep(a, b, count=1):
    global s
    assert s.count(a) == count, (s.count(a), a[:80])
    s = s.replace(a, b)


# members
rep('''    CKDataArray *array = nullptr;
    int row = 0, col = 0;
''', '''    CKDataArray *array = nullptr;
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
''')

# Run: pass delta
rep('''        if (compact && owned)
            return RunCompact(graph);
''', '''        if (compact && owned)
            return kept.on ? RunKept(graph, delta) : RunCompact(graph);
''')

# Enter: the kept state
rep('''        owned = true;
        execOwned = false;
        pattern = 0;
        sinceEnter = 0;
        imageValid = false;
''', '''        if (ctx->m_NativeMode >= 4 && readers == 0)
            readers = OnlyThisGraphUses(root) ? 1 : -1;
        kept.on = ctx->m_NativeMode >= 4 && readers == 1;
        kept.dirty = false;
        kept.nextTick = verifyTime.F();
        owned = true;
        execOwned = false;
        pattern = 0;
        sinceEnter = 0;
        imageValid = false;
''')

# Release flushes first; Observe
rep('''    void Release() {
        owned = false;
''', '''    // The parameters as the interpreter would have them.
    void Flush() {
        if (!kept.dirty)
            return;
        cellSample.I() = kept.sample;
        elapsedOut.F() = kept.elapsed;
        realTime.F() = kept.elapsed;
        res.F() = kept.res;
        resLocal.F() = kept.res;
        kept.dirty = false;
    }
    void Observe(CKBehavior *) override {
        if (owned)
            Flush();
    }

    // `o` is `root` or belongs to it (a block, an operation, a parameter of one).
    static CKBOOL Inside(CKObject *o, CKBehavior *root) {
        for (int depth = 0; o && depth < 64; ++depth) {
            if (o == root)
                return TRUE;
            if (CKIsChildClassOf(o, CKCID_BEHAVIOR))
                o = ((CKBehavior *)o)->GetParent();
            else if (CKIsChildClassOf(o, CKCID_PARAMETEROPERATION))
                o = ((CKParameterOperation *)o)->GetOwner();
            else if (CKIsChildClassOf(o, CKCID_PARAMETER))
                o = ((CKParameter *)o)->GetOwner();
            else
                return FALSE;
        }
        return FALSE;
    }
    // Every input parameter reading a kept parameter, and every output
    // parameter writing to one, belongs to this script (looked at once).
    CKBOOL OnlyThisGraphUses(CKBehavior *root) {
        CKParameter *keptParams[] = {elapsedOut.param, realTime.param, res.param, resLocal.param, cellSample.param, verifyTime.param};
        auto isKept = [&](CKParameter *q) {
            for (CKParameter *k : keptParams)
                if (q == k)
                    return true;
            return false;
        };
        int count = ctx->GetObjectsCountByClassID(CKCID_PARAMETERIN);
        CK_ID *ids = ctx->GetObjectsListByClassID(CKCID_PARAMETERIN);
        for (int i = 0; i < count; ++i) {
            CKParameterIn *pin = (CKParameterIn *)ctx->GetObject(ids[i]);
            if (pin && isKept(pin->GetRealSource()) && !Inside(pin->GetOwner(), root))
                return FALSE;
        }
        count = ctx->GetObjectsCountByClassID(CKCID_PARAMETEROUT);
        ids = ctx->GetObjectsListByClassID(CKCID_PARAMETEROUT);
        for (int i = 0; i < count; ++i) {
            CKParameterOut *out = (CKParameterOut *)ctx->GetObject(ids[i]);
            if (!out)
                continue;
            for (int k = 0; k < out->GetDestinationCount(); ++k)
                if (isKept(out->GetDestination(k)) && !Inside(out, root))
                    return FALSE;
        }
        return TRUE;
    }

    void Release() {
        Flush();
        owned = false;
''')

# Verify: delta
rep('''    void Verify(CKBehavior *root) {
        bool bad = !Guard(root, true) || !tn->Guard(timer, true);
''', '''    void Verify(CKBehavior *root) {
        bool bad = !Guard(root, true) || !tn->Guard(timer, true);
        if (kept.on && kept.nextTick != verifyTime.F())
            bad = true;
''')

# The point path shared by both frames
rep('''        } else {
            const EnergyTimerNative::Point &pt = tn->point;
            const float next = nextTick + timeFactor.F();   // Op: next tick += TimeFactor
            verifyOut.F() = next;
            verifyTime.F() = next;
            cellValue.I() = points;                          // Get Cell -> Energy
            energy.I() = points;
            pt.addOp->NativeMarkExecuted(TRUE);
            pt.getCell->NativeMarkExecuted(TRUE);
            pt.test->NativeMarkExecuted(TRUE);
            if (points != 0) {                               // Test: Energy != 0
                subRes.I() = points - 1;                     // Op: Energy - 1 -> Energy
                energy.I() = points - 1;
                array->SetElementValueFromParameter(row, col, energy.param);   // Set Cell
                pt.subOp->NativeMarkExecuted(TRUE);
                pt.setCell->NativeMarkExecuted(TRUE);
                pt.setLoop->SetActivationDelay(0);
                SetPattern(1);
            } else {
                pt.zeroLoop->SetActivationDelay(0);
                SetPattern(2);
            }
            ++ctx->m_NativeStat[kStatDeduct];
        }
''', '''        } else {
            TakePoint(nextTick, points);
        }
''')

rep('''    // kOptParamApi: the reads the blocks make, the way they make them.
''', '''    // The point path: a tick of TimeFactor ms is due.
    void TakePoint(float nextTick, int points) {
        const EnergyTimerNative::Point &pt = tn->point;
        const float next = nextTick + timeFactor.F();   // Op: next tick += TimeFactor
        verifyOut.F() = next;
        verifyTime.F() = next;
        kept.nextTick = next;
        cellValue.I() = points;                          // Get Cell -> Energy
        energy.I() = points;
        pt.addOp->NativeMarkExecuted(TRUE);
        pt.getCell->NativeMarkExecuted(TRUE);
        pt.test->NativeMarkExecuted(TRUE);
        if (points != 0) {                               // Test: Energy != 0
            subRes.I() = points - 1;                     // Op: Energy - 1 -> Energy
            energy.I() = points - 1;
            array->SetElementValueFromParameter(row, col, energy.param);   // Set Cell
            pt.subOp->NativeMarkExecuted(TRUE);
            pt.setCell->NativeMarkExecuted(TRUE);
            pt.setLoop->SetActivationDelay(0);
            SetPattern(1);
        } else {
            pt.zeroLoop->SetActivationDelay(0);
            SetPattern(2);
        }
        ++ctx->m_NativeStat[kStatDeduct];
    }

    // A compact frame whose steady values stay in `kept` (m_NativeMode 4).
    CKBOOL RunKept(CKBehavior *root, float delta) {
        // Decide, writing nothing.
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
        const float r = elapsed - kept.nextTick;       // Timer.Op
        const int points = (int)*cell;                 // Get Cell (root), then the point path's

        // Commit.
        if (tm->m_Timing)
            tm->m_Time += delta;
        if (!execOwned) {
            for (int i = 0; i < kSteady; ++i)
                steady[i]->NativeMarkExecuted(FALSE);
            execOwned = true;
        }
        if (r >= 0.0f) {                               // Timer.Test: a point frame writes the parameters itself
            cellSample.I() = points;
            elapsedOut.F() = elapsed;
            realTime.F() = elapsed;
            res.F() = r;
            resLocal.F() = r;
            kept.dirty = false;
            TakePoint(kept.nextTick, points);
        } else {
            kept.elapsed = elapsed;
            kept.res = r;
            kept.sample = points;
            kept.dirty = true;
            SetPattern(0);
        }
        if (ctx->m_NativeOpt & kOptVerify) {
            image = root->NativeImageHash();
            imageValid = true;
        }
        ++ctx->m_NativeStat[kStatCompact];
        return TRUE;
    }

    // kOptParamApi: the reads the blocks make, the way they make them.
''')
io.open(p, 'w', encoding='utf-8', newline='').write(s)
print('ok')
