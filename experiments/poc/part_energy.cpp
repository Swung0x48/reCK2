// ---- Gameplay_Energy ----------------------------------------------------------
//
// Steady frame (every frame of play, from the census of 2026-12-18):
//   root:  Get Cell (In active; Found -> Get Cell.In, delay 1: reads the points
//          every frame), 2D Text, TT_Timer, Switch On Message, Timer (graph),
//          in m_SubBehaviors order; only Get Cell has an output.
//   Timer: Op (In active from last frame: res = elapsed - next tick time),
//          Op.Out -> Test.In (delay 0), Test.False -> Op.In (delay 1).
// Point frame (Test.True, every TimeFactor ms):
//   Timer: ... Test.True -> Op (next tick time += TimeFactor) -> Get Cell
//          (points) -> Test (points != 0) -> True: Op (points - 1) -> Set Cell
//          -> Op.In (delay 1);  False: -> Op.In (delay 1).
// A message, a pause, a life lost or gained leave these paths and go to the
// interpreter.

// The single link leaving `out` when it enters input 0 of a building block of
// prototype `guid` with a delay that is zero (delayed FALSE) or not.
CKBehavior *Next(CKBehaviorIO *out, const CKGUID &guid, CKBOOL delayed, CKBehaviorLink **link) {
    CKBehaviorLink *l = CKBehavior::NativeOnlyLink(out);
    if (!l || !l->GetOutBehaviorIO())
        return nullptr;
    CKBehavior *target = l->GetOutBehaviorIO()->GetOwner();
    if (!target || !CKBehavior::NativeHasFunction(target) || target->GetPrototypeGuid() != guid)
        return nullptr;
    if (target->GetInputCount() < 1 || l->GetOutBehaviorIO() != target->GetInput(0))
        return nullptr;
    if ((l->GetInitialActivationDelay() != 0) != (delayed != 0))
        return nullptr;
    *link = l;
    return target;
}

struct EnergyTimerNative : BehaviorNative {
    BehaviorLinkPlan *plan = nullptr;
    SubState state;
    CKBehavior *op = nullptr, *test = nullptr;
    CKBehaviorIO *opOut = nullptr, *testFalse = nullptr;
    CKBehaviorLink *opToTest = nullptr, *testLoop = nullptr;
    OpSubtractInline opInline;
    TestInline testInline;
    bool opInlined = false, testInlined = false;
    bool lastClean = false;   // the last Run was a whole steady frame

    // The point path (compact frames only; the others leave it to the interpreter).
    struct Point {
        bool bound = false;
        CKBehavior *addOp = nullptr, *getCell = nullptr, *test = nullptr, *subOp = nullptr, *setCell = nullptr;
        CKBehaviorLink *due = nullptr, *addGet = nullptr, *getTest = nullptr, *testSub = nullptr, *subSet = nullptr;
        CKBehaviorLink *setLoop = nullptr, *zeroLoop = nullptr;
    } point;

    static EnergyTimerNative *Bind(CKBehavior *timer) {
        BehaviorLinkPlan *plan = UsablePlan(timer);
        if (!plan || timer->GetInputCount() < 1)
            return nullptr;
        CKBehaviorLink *entry = CKBehavior::NativeOnlyLink(timer->GetInput(0));
        if (!entry || !entry->GetOutBehaviorIO())
            return nullptr;
        CKBehavior *op = entry->GetOutBehaviorIO()->GetOwner();
        if (!op || op == timer || !op->IsUsingFunction() || op->GetPrototypeGuid() != kOpGuid)
            return nullptr;
        if (op->GetInputCount() != 1 || op->GetOutputCount() != 1 || entry->GetOutBehaviorIO() != op->GetInput(0))
            return nullptr;
        CKBehaviorLink *opToTest = CKBehavior::NativeOnlyLink(op->GetOutput(0));
        if (!opToTest || !opToTest->GetOutBehaviorIO())
            return nullptr;
        CKBehavior *test = opToTest->GetOutBehaviorIO()->GetOwner();
        if (!test || test == timer || !test->IsUsingFunction() || test->GetPrototypeGuid() != kTestGuid)
            return nullptr;
        if (test->GetOutputCount() != 2 || !LinkTo(op->GetOutput(0), test, 0, FALSE))
            return nullptr;
        CKBehaviorLink *testLoop = LinkTo(test->GetOutput(1), op, 0, TRUE);
        if (!testLoop)
            return nullptr;
        if (!CKBehavior::NativeHasFunction(op) || !CKBehavior::NativeHasFunction(test))
            return nullptr;

        EnergyTimerNative *native = new EnergyTimerNative;
        native->plan = plan;
        native->state.Capture(timer);
        if (native->state.IndexOf(op) < 0 || native->state.IndexOf(test) < 0) {
            delete native;
            return nullptr;
        }
        native->state.ExpectActive(op);
        native->op = op;
        native->test = test;
        native->opOut = op->GetOutput(0);
        native->testFalse = test->GetOutput(1);
        native->opToTest = opToTest;
        native->testLoop = testLoop;
        native->opInlined = native->opInline.Bind(op) != FALSE;
        native->testInlined = native->testInline.Bind(test) != FALSE;
        native->BindPoint();
        return native;
    }

    void BindPoint() {
        Point &p = point;
        p.addOp = Next(test->GetOutput(0), kOpGuid, FALSE, &p.due);
        if (!p.addOp || p.addOp->GetOutputCount() != 1)
            return;
        p.getCell = Next(p.addOp->GetOutput(0), kGetCellGuid, FALSE, &p.addGet);
        if (!p.getCell || p.getCell->GetOutputCount() != 2)
            return;
        p.test = Next(p.getCell->GetOutput(0), kTestGuid, FALSE, &p.getTest);
        if (!p.test || p.test->GetOutputCount() != 2)
            return;
        p.subOp = Next(p.test->GetOutput(0), kOpGuid, FALSE, &p.testSub);
        if (!p.subOp || p.subOp->GetOutputCount() != 1)
            return;
        p.setCell = Next(p.subOp->GetOutput(0), kSetCellGuid, FALSE, &p.subSet);
        if (!p.setCell || p.setCell->GetOutputCount() != 2)
            return;
        p.setLoop = LinkTo(p.setCell->GetOutput(0), op, 0, TRUE);
        p.zeroLoop = LinkTo(p.test->GetOutput(1), op, 0, TRUE);
        if (!p.setLoop || !p.zeroLoop)
            return;
        CKBehavior *all[] = {op, test, p.addOp, p.getCell, p.test, p.subOp, p.setCell};
        for (int i = 0; i < 7; ++i)
            for (int j = i + 1; j < 7; ++j)
                if (all[i] == all[j])
                    return;
        p.bound = true;
    }

    CKBOOL Guard(CKBehavior *graph, bool tier2) const {
        if (!graph->NativeQuiet(plan) || !state.Holds(graph))
            return FALSE;
        if (CKBehavior::NativeActiveInputs(op) != 1)
            return FALSE;
        if (tier2 && ((opInlined && !opInline.Holds()) || (testInlined && !testInline.Holds())))
            return FALSE;
        return TRUE;
    }

    CKBOOL Run(CKBehavior *graph, float delta) override {
        lastClean = false;
        const bool tier2 = graph->GetCKContext()->m_NativeMode >= 2;
        if (!Guard(graph, tier2))
            return FALSE;
        graph->NativePreamble(plan);

        if (!tier2)
            graph->NativeExecSub(op, delta);
        else if (opInlined)
            RunInline(graph, op, [&] { return opInline.Run(graph); });
        else
            RunInline(graph, op, [&] { return graph->NativeCallFunction(op); });
        if (CKBehavior::NativeActiveOutputs(op) != 1) {
            graph->NativeDeopt(nullptr, 0, op, 1, delta);
            return TRUE;
        }
        opOut->Activate(FALSE);
        graph->NativeFireToIdle(opToTest);

        if (!tier2)
            graph->NativeExecSub(test, delta);
        else if (testInlined)
            RunInline(graph, test, [&] { return testInline.Run(graph); });
        else
            RunInline(graph, test, [&] { return graph->NativeCallFunction(test); });
        if (CKBehavior::NativeActiveOutputs(test) != 2) {   // False only
            graph->NativeDeopt(nullptr, 0, test, 2, delta);
            return TRUE;
        }
        testFalse->Activate(FALSE);
        graph->NativeQueueDelayed(testLoop);

        if (tier2)
            graph->NativeEndOne(testLoop);
        else
            graph->NativeEnd();
        lastClean = true;
        return TRUE;
    }

    // The steady frame's scheduling with the blocks' bodies left out (kOptChurn).
    void Churn(CKBehavior *graph) {
        graph->NativePreamble(plan);
        graph->NativeEnterSub(op);
        opInline.in->Activate(FALSE);
        opInline.out->Activate(TRUE);
        graph->NativeLeaveSub(op, CKBR_OK);
        opOut->Activate(FALSE);
        graph->NativeFireToIdle(opToTest);
        graph->NativeEnterSub(test);
        testInline.in->Activate(FALSE);
        testInline.isFalse->Activate(TRUE);
        graph->NativeLeaveSub(test, CKBR_OK);
        testFalse->Activate(FALSE);
        graph->NativeQueueDelayed(testLoop);
        graph->NativeEndOne(testLoop);
    }
};

// CKContext::m_NativeOpt: work added back to a compact frame (each leaves the
// same state; they measure what the compact frame saves) and its self-check.
enum NativeOpt {
    kOptGuard = 1,        // the interpreter-state guard of both graphs, every frame
    kOptText = 2,         // 2D Text's own function, every frame (a client needs it)
    kOptExecListed = 4,   // EXECUTEDLASTFRAME set and listed every frame, as Execute does
    kOptParamApi = 8,     // parameter reads and writes through the CK calls the blocks use
    kOptChurn = 16,       // the steady frame's scheduling: flags, IOs, links, end of graph
    kOptVerify = 32,      // DIAG: guard + state image compared around every compact frame
};

// TT_Toolbox_RT/TimeManager.h, the manager behind TT_Timer (prototype: its
// layout repeated here; checked at every entry against what TT_Timer wrote).
class TTTimeManagerLayout : public CKBaseManager {
public:
    bool m_Timing;
    float m_Time;
private:
    TTTimeManagerLayout();
};
const CKGUID kTTTimeManagerGuid(0x60632E28, 0x7D3B3C7D);
const CKGUID kOpAddition(0x33cc6b49, 0x3589282b);
const CKGUID kOpSubtraction(0x67641171, 0x6499077A);

// A parameter's 4-byte value, through its buffer.
struct Slot {
    CKParameter *param = nullptr;
    void *data = nullptr;

    CKBOOL Open(CKParameter *p) {
        param = p;
        data = nullptr;
        if (!p || p->GetDataSize() != 4)
            return FALSE;
        if (CKIsChildClassOf(p, CKCID_PARAMETEROUT) && (p->GetObjectFlags() & CK_PARAMETEROUT_PARAMOP))
            return FALSE;
        data = p->GetWriteDataPtr();
        return data != nullptr;
    }
    float &F() const { return *(float *)data; }
    int &I() const { return *(int *)data; }
};

struct EnergyRootNative : BehaviorNative {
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
    bool direct = false;      // mode 6: the root behaviour points straight at this frame (CKBehavior::NativeSetHot)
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
    SubState state;
    CKBehavior *timer = nullptr, *text = nullptr, *ttTimer = nullptr;
    // The steady frame's sub-behaviours in run order (m_SubBehaviors order),
    // the outputs each leaves active and, for Get Cell, the link that follows.
    CKBehavior *run[kSteps] = {};
    CKDWORD expectInputs[kSteps] = {};
    CKDWORD expectOutputs[kSteps] = {};
    CKBehaviorLink *follow[kSteps] = {};
    GetCellInline cellInline;
    SwitchInline switchInline;
    bool cellInlined = false, switchInlined = false;
    CKBehaviorLink *cellLoop = nullptr;

    // ---- the rest of the compact frames' state ----
    unsigned long long image = 0;
    EnergyTimerNative *tn = nullptr;
    int readers = 0;           // 0 not looked yet, 1 only this graph uses the kept parameters, -1 something else does
    Slot elapsedOut, realTime, res, resLocal, verifyTime, verifyOut, timeFactor;
    Slot cellSample, cellValue, energy, subRes;
    enum { kPins = 24 };
    PinSource pins[kPins];
    int pinCount = 0;
    CKBehavior *steady[kSteady] = {};
    CK_ID steadyId[kSteady] = {};

    ~EnergyRootNative() override {
        if (watching && array->NativeWatcher() == rootGraph)
            array->NativeWatch(nullptr);
    }

    static EnergyRootNative *Bind(CKBehavior *root) {
        BehaviorLinkPlan *plan = UsablePlan(root);
        if (!plan)
            return nullptr;
        CKBehavior *getCell = UniqueSub(root, kGetCellGuid);
        CKBehavior *text = UniqueSub(root, kText2DGuid);
        CKBehavior *ttTimer = UniqueSub(root, kTTTimerGuid);
        CKBehavior *switchMsg = UniqueSub(root, kSwitchOnMessageGuid);
        CKBehavior *timer = UniqueSubGraph(root, "Timer");
        if (!getCell || !text || !ttTimer || !switchMsg || !timer)
            return nullptr;
        if (getCell->GetOutputCount() != 2)
            return nullptr;
        if (!CKBehavior::NativeHasFunction(getCell) || !CKBehavior::NativeHasFunction(text) ||
            !CKBehavior::NativeHasFunction(ttTimer) || !CKBehavior::NativeHasFunction(switchMsg))
            return nullptr;
        CKBehaviorLink *cellLoop = LinkTo(getCell->GetOutput(0), getCell, 0, TRUE);
        if (!cellLoop)
            return nullptr;

        EnergyRootNative *native = new EnergyRootNative;
        native->plan = plan;
        native->timer = timer;
        native->text = text;
        native->ttTimer = ttTimer;
        native->cellLoop = cellLoop;
        native->cellInlined = native->cellInline.Bind(getCell) != FALSE;
        native->switchInlined = native->switchInline.Bind(switchMsg) != FALSE;
        native->state.Capture(root);
        CKBehavior *steady[kSteps] = {getCell, text, ttTimer, switchMsg, timer};
        // Run order = m_SubBehaviors order (BuildIteratorStack puts index 0 on top).
        int order[kSteps];
        for (int i = 0; i < kSteps; ++i) {
            order[i] = native->state.IndexOf(steady[i]);
            if (order[i] < 0) {
                delete native;
                return nullptr;
            }
            native->state.ExpectActive(steady[i]);
        }
        for (int i = 0; i < kSteps; ++i) {
            int rank = 0;
            for (int j = 0; j < kSteps; ++j)
                if (order[j] < order[i])
                    ++rank;
            native->run[rank] = steady[i];
            if (steady[i] == getCell) {
                native->expectInputs[rank] = 1;    // In
                native->expectOutputs[rank] = 1;   // Found
                native->follow[rank] = cellLoop;
            }
        }
        return native;
    }

    BehaviorNative *BindChild(CKBehavior *child) override {
        return child == timer ? EnergyTimerNative::Bind(child) : nullptr;
    }

    CKBOOL Guard(CKBehavior *graph, bool tier2) const {
        if (!graph->NativeQuiet(plan) || !state.Holds(graph))
            return FALSE;
        for (int i = 0; i < kSteps; ++i)
            if (CKBehavior::NativeActiveInputs(run[i]) != expectInputs[i])
                return FALSE;
        if (tier2 && cellInlined && !cellInline.Holds())
            return FALSE;
        return TRUE;
    }

    CKBOOL Run(CKBehavior *graph, float delta) override {
        if (owned)   // only compact modes set it
            return kept.on ? RunKept(graph, delta) : RunCompact(graph);
        CKContext *context = graph->GetCKContext();
        const bool compact = context->m_NativeMode >= 3;
        const bool tier2 = context->m_NativeMode >= 2;
        if (!Guard(graph, tier2))
            return FALSE;
        graph->NativePreamble(plan);

        EnergyTimerNative *timerNative = (EnergyTimerNative *)CKBehavior::NativeOf(timer);
        if (timerNative)
            timerNative->lastClean = false;
        for (int i = 0; i < kSteps; ++i) {
            CKBehavior *sub = run[i];
            if (!tier2 || sub == timer)
                graph->NativeExecSub(sub, delta);
            else if (sub == cellInline.beh && cellInlined)
                RunInline(graph, sub, [&] { return cellInline.Run(graph); });
            else if (sub == switchInline.beh && switchInlined)
                RunInline(graph, sub, [&] { return switchInline.Run(graph); });
            else
                RunInline(graph, sub, [&] { return graph->NativeCallFunction(sub); });
            if (CKBehavior::NativeActiveOutputs(sub) != expectOutputs[i]) {
                graph->NativeDeopt(run + i + 1, kSteps - 1 - i, sub, i + 1, delta);
                return TRUE;
            }
            if (follow[i]) {
                sub->GetOutput(0)->Activate(FALSE);
                graph->NativeQueueDelayed(follow[i]);
            }
        }
        if (tier2)
            graph->NativeEndOne(cellLoop);
        else
            graph->NativeEnd();
        // A whole steady frame through the interpreter's own state: the next
        // one can be compact.
        timerNative = (EnergyTimerNative *)CKBehavior::NativeOf(timer);
        if (compact && timerNative && timerNative->lastClean)
            Enter(graph, timerNative);
        return TRUE;
    }

    // ---- compact frames ----

    CKBOOL Pin(CKParameterIn *pin, CKParameter **src) {
        if (pinCount >= kPins || !pins[pinCount].Bind(pin))
            return FALSE;
        *src = pins[pinCount].src;
        ++pinCount;
        return TRUE;
    }
    static CKParameter *OnlyDest(CKParameterOut *out) {
        return out && out->GetDestinationCount() == 1 ? out->GetDestination(0) : nullptr;
    }
    static CKBOOL IntIs(CKParameter *p, int value) {
        return p && p->GetDataSize() == 4 && p->GetReadDataPtr(FALSE) && *(int *)p->GetReadDataPtr(FALSE) == value;
    }
    static CKBOOL OpIs(CKBehavior *opBlock, CK_PARAMETEROPERATION fct) {
        CKParameterLocal *local = opBlock->GetLocalParameter(0);
        OpSubtractInline::LocalOpStruct *os = local ? (OpSubtractInline::LocalOpStruct *)local->GetReadDataPtr() : nullptr;
        return fct && os && os->opfct == fct && !os->swap;
    }
    // A Get Cell / Set Cell block's target array, row and column as they are now.
    CKBOOL CellOf(CKBehavior *block, CKDataArray **a, int *r, int *c) {
        CKParameter *target = nullptr, *rowSrc = nullptr, *colSrc = nullptr;
        if (!block->GetTargetParameter() || !Pin(block->GetTargetParameter(), &target) ||
            !Pin(block->GetInputParameter(0), &rowSrc) || !Pin(block->GetInputParameter(1), &colSrc))
            return FALSE;
        if (!target || !rowSrc || !colSrc || target->GetDataSize() != 4 || rowSrc->GetDataSize() != 4 || colSrc->GetDataSize() != 4)
            return FALSE;
        CKObject *obj = ctx->GetObject(*(CK_ID *)target->GetReadDataPtr(FALSE));
        if (!CKIsChildClassOf(obj, CKCID_DATAARRAY))
            return FALSE;
        *a = (CKDataArray *)obj;
        *r = *(int *)rowSrc->GetReadDataPtr(FALSE);
        *c = *(int *)colSrc->GetReadDataPtr(FALSE);
        return TRUE;
    }

    // After a whole steady frame run through the interpreter's own state:
    // everything a compact frame takes for granted, checked as it is now.
    // DIAG ONLY: which check kept compact frames from starting.
    static void EnterRefused(int line) {
        static int seen[16], count[16], used = 0;
        int k = 0;
        while (k < used && seen[k] != line)
            ++k;
        if (k == used && used < 16)
            seen[used++] = line;
        if (k < 16 && count[k]++ < 2)
            fprintf(stderr, "ck compact: enter refused at line %d\n", line);
    }

    void Enter(CKBehavior *root, EnergyTimerNative *timerNative) {
        ctx = root->GetCKContext();
        tn = timerNative;
        const EnergyTimerNative::Point &pt = tn->point;
        if (!pt.bound || !tn->opInlined || !tn->testInlined || !cellInlined || !switchInlined)
            return EnterRefused(__LINE__);
        if (timer->NativePlan() != tn->plan || root->NativePlan() != plan)
            return EnterRefused(__LINE__);
        owner = root->GetOwner();
        tm = (TTTimeManagerLayout *)ctx->GetManagerByGuid(kTTTimeManagerGuid);
        if (!owner || !tm)
            return EnterRefused(__LINE__);
        CKParameterManager *pm = ctx->GetParameterManager();
        pinCount = 0;

        // TT_Timer: elapsed -> real Time.
        CKParameterOut *elapsed = ttTimer->GetOutputParameter(0);
        if (!elapsedOut.Open(elapsed) || !realTime.Open(OnlyDest(elapsed)))
            return EnterRefused(__LINE__);
        // The manager's layout, against what TT_Timer just wrote: the time after
        // this frame, or (paused: the time does not advance) one frame ahead of it.
        const float timerNow = tm->m_Timing ? tm->m_Time : tm->m_Time + ctx->m_BehaviorContext.DeltaTime;
        if (memcmp(&timerNow, elapsedOut.data, 4) != 0)
            return EnterRefused(__LINE__);
        // Timer.Op: res = real Time - next tick; Timer.Test: res >= 0.
        CKParameter *src = nullptr;
        if (!Pin(tn->op->GetInputParameter(0), &src) || src != realTime.param)
            return EnterRefused(__LINE__);
        if (!Pin(tn->op->GetInputParameter(1), &src) || !verifyTime.Open(src))
            return EnterRefused(__LINE__);
        if (!OpIs(tn->op, pm->GetOperationFunction(kOpSubtraction, CKPGUID_FLOAT, CKPGUID_FLOAT, CKPGUID_FLOAT)))
            return EnterRefused(__LINE__);
        CKParameterOut *resOut = tn->op->GetOutputParameter(0);
        if (!res.Open(resOut) || !resLocal.Open(OnlyDest(resOut)))
            return EnterRefused(__LINE__);
        if (!Pin(tn->test->GetInputParameter(0), &src) || !IntIs(src, 6))   // >=
            return EnterRefused(__LINE__);
        if (!Pin(tn->test->GetInputParameter(1), &src) || src != res.param || tn->testInline.kind[0] != 0)
            return EnterRefused(__LINE__);
        if (!Pin(tn->test->GetInputParameter(2), &src) || src != nullptr || tn->testInline.kind[1] != 0)
            return EnterRefused(__LINE__);
        // Point path: next tick += TimeFactor; points = cell; points != 0: points - 1 -> cell.
        if (!Pin(pt.addOp->GetInputParameter(0), &src) || src != verifyTime.param)
            return EnterRefused(__LINE__);
        if (!Pin(pt.addOp->GetInputParameter(1), &src) || !timeFactor.Open(src))
            return EnterRefused(__LINE__);
        if (!OpIs(pt.addOp, pm->GetOperationFunction(kOpAddition, CKPGUID_FLOAT, CKPGUID_FLOAT, CKPGUID_FLOAT)))
            return EnterRefused(__LINE__);
        CKParameterOut *addOut = pt.addOp->GetOutputParameter(0);
        if (!verifyOut.Open(addOut) || OnlyDest(addOut) != verifyTime.param)
            return EnterRefused(__LINE__);
        CKParameterOut *cellOut = pt.getCell->GetOutputParameter(0);
        if (!cellValue.Open(cellOut) || cellOut->GetGUID() != CKPGUID_INT || !energy.Open(OnlyDest(cellOut)))
            return EnterRefused(__LINE__);
        if (!Pin(pt.test->GetInputParameter(0), &src) || !IntIs(src, 2))   // !=
            return EnterRefused(__LINE__);
        if (!Pin(pt.test->GetInputParameter(1), &src) || src != energy.param || pt.test->GetInputParameter(1)->GetGUID() != CKPGUID_INT)
            return EnterRefused(__LINE__);
        if (!Pin(pt.test->GetInputParameter(2), &src) || !IntIs(src, 0) || pt.test->GetInputParameter(2)->GetGUID() != CKPGUID_INT)
            return EnterRefused(__LINE__);
        if (!Pin(pt.subOp->GetInputParameter(0), &src) || src != energy.param)
            return EnterRefused(__LINE__);
        if (!Pin(pt.subOp->GetInputParameter(1), &src) || !IntIs(src, 1))
            return EnterRefused(__LINE__);
        if (!OpIs(pt.subOp, pm->GetOperationFunction(kOpSubtraction, CKPGUID_INT, CKPGUID_INT, CKPGUID_INT)))
            return EnterRefused(__LINE__);
        CKParameterOut *subOut = pt.subOp->GetOutputParameter(0);
        if (!subRes.Open(subOut) || OnlyDest(subOut) != energy.param)
            return EnterRefused(__LINE__);
        if (pt.setCell->GetInputParameterCount() < 3 || !Pin(pt.setCell->GetInputParameter(2), &src) || src != energy.param)
            return EnterRefused(__LINE__);
        // One INT cell, read by the root's Get Cell and read and written by the point path.
        CKDataArray *a1 = nullptr, *a2 = nullptr;
        int r1 = 0, c1 = 0, r2 = 0, c2 = 0;
        if (!CellOf(cellInline.beh, &array, &row, &col) || !CellOf(pt.getCell, &a1, &r1, &c1) || !CellOf(pt.setCell, &a2, &r2, &c2))
            return EnterRefused(__LINE__);
        if (a1 != array || a2 != array || r1 != row || r2 != row || c1 != col || c2 != col)
            return EnterRefused(__LINE__);
        if (!array->GetElement(row, col) || array->GetColumnType(col) != CKARRAYTYPE_INT)
            return EnterRefused(__LINE__);
        CKParameterOut *sample = cellInline.out;
        if (!cellSample.Open(sample) || sample->GetGUID() != CKPGUID_INT || sample->GetDestinationCount() != 0)
            return EnterRefused(__LINE__);

        CKBehavior *list[kSteady] = {run[0], run[1], run[2], run[3], run[4], tn->op, tn->test};
        for (int i = 0; i < kSteady; ++i) {
            steady[i] = list[i];
            steadyId[i] = list[i]->GetID();
        }
        if (ctx->m_NativeMode >= 4 && readers == 0)
            readers = OnlyThisGraphUses(root) ? 1 : -1;
        kept.on = ctx->m_NativeMode >= 4 && readers == 1;
        kept.dirty = false;
        kept.nextTick = verifyTime.F();
        owned = true;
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
            if (ctx->m_NativeMode >= 6) {
                root->NativeSetHot(this);
                direct = true;
            }
            if (ctx->m_NativeMode >= 7) {
                // DIAG experiment: the behaviour manager reads these lines when
                // the script phase starts (CKBehaviorManager::Execute).
                ctx->m_NativeEarly[0] = this;
                ctx->m_NativeEarly[1] = tm;
                ctx->m_NativeEarly[2] = cellPtr;
                ctx->m_NativeEarly[3] = root;
                ctx->m_NativeEarlyCount = 4;
            }
        }
        if (ctx->m_NativeOpt & kOptVerify) {
            image = root->NativeImageHash();
            imageValid = true;
        }
        ++ctx->m_NativeStat[kStatEnter];
    }

    // The parameters as the interpreter would have them.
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
        if (watching) {
            if (array->NativeWatcher() == rootGraph)
                array->NativeWatch(nullptr);
            watching = false;
        }
        if (direct) {
            rootGraph->NativeSetHot(nullptr);
            direct = false;
            ctx->m_NativeEarlyCount = 0;
        }
        if (execOwned) {
            // What CKBehaviorManager::PreProcess does to a listed behaviour.
            for (int i = 0; i < kSteady; ++i) {
                CKObject *obj = ctx->GetObject(steadyId[i]);
                if (obj == steady[i] && CKIsChildClassOf(obj, CKCID_BEHAVIOR))
                    steady[i]->NativeClearExecuted();
            }
            execOwned = false;
        }
    }
    CKBOOL Leave() {
        Release();
        ++ctx->m_NativeStat[kStatLeave];
        return FALSE;
    }
    void Touched(CKBehavior *) override {
        if (!owned)
            return;
        ++ctx->m_NativeStat[kStatTouched];
        Release();
    }

    // The Timer graph's links that carry TRIGGERED after a frame of `p`.
    void SetPattern(int p) {
        if (p == pattern)
            return;
        const EnergyTimerNative::Point &pt = tn->point;
        CKBehaviorLink *all[] = {tn->opToTest, tn->testLoop, pt.due, pt.addGet, pt.getTest, pt.testSub, pt.subSet, pt.setLoop, pt.zeroLoop};
        static const bool on[3][9] = {
            {true, true, false, false, false, false, false, false, false},
            {true, false, true, true, true, true, true, true, false},
            {true, false, true, true, true, false, false, false, true},
        };
        std::vector<CKBehaviorLink *> &triggered = tn->plan->triggered;
        triggered.clear();
        for (int i = 0; i < 9; ++i) {
            CKBehavior::NativeSetLinkTriggered(all[i], on[p][i]);
            if (on[p][i])
                triggered.push_back(all[i]);
        }
        pattern = p;
    }

    void Verify(CKBehavior *root) {
        bool bad = !Guard(root, true) || !tn->Guard(timer, true);
        if (kept.on && kept.nextTick != verifyTime.F())
            bad = true;
        for (int i = 0; i < pinCount && !bad; ++i)
            bad = !pins[i].Holds();
        if (!bad && imageValid && root->NativeImageHash() != image)
            bad = true;
        if (!bad && (array != ctx->GetObject(array->GetID()) || owner != root->GetOwner()))
            bad = true;
        if (bad)
            ++ctx->m_NativeStat[kStatViolation];
    }

    void Churn(CKBehavior *root) {
        root->NativePreamble(plan);
        for (int i = 0; i < kSteps; ++i) {
            CKBehavior *sub = run[i];
            if (sub == timer) {
                sub->NativeMarkExecuted(TRUE);
                tn->Churn(sub);
            } else {
                root->NativeEnterSub(sub);
                int result = CKBR_ACTIVATENEXTFRAME;
                if (sub == cellInline.beh) {
                    cellInline.in->Activate(FALSE);
                    cellInline.found->Activate(TRUE);
                    result = CKBR_OK;
                }
                root->NativeLeaveSub(sub, result);
            }
            if (follow[i]) {
                sub->GetOutput(0)->Activate(FALSE);
                root->NativeQueueDelayed(follow[i]);
            }
        }
        root->NativeEndOne(cellLoop);
    }

    CKBOOL RunCompact(CKBehavior *root) {
        const int opt = ctx->m_NativeOpt;
        // Decide, writing nothing.
        if (owner->GetLastFrameMessageCount())
            return Leave();
        if (ctx->m_NativeExitEvery && ++sinceEnter >= ctx->m_NativeExitEvery)
            return Leave();
        if (opt & kOptVerify)
            Verify(root);
        if ((opt & kOptGuard) && !(Guard(root, true) && tn->Guard(timer, true)))
            ++ctx->m_NativeStat[kStatGuardFail];
        CKUINTPTR *cell = array->GetElement(row, col);
        if (!cell)
            return Leave();
        const float dt = ctx->m_BehaviorContext.DeltaTime;
        const float elapsed = tm->m_Time + dt;        // TT_Timer
        float nextTick = verifyTime.F();
        if (opt & kOptParamApi)
            ParamReads(&nextTick);
        const float r = elapsed - nextTick;            // Timer.Op
        const bool due = r >= 0.0f;                    // Timer.Test
        const int points = (int)*cell;                 // Get Cell (root), then the point path's

        // Commit.
        if (tm->m_Timing)
            tm->m_Time += dt;
        if (opt & kOptParamApi) {
            cellInline.out->SetValue(cell);
            ttTimer->SetOutputParameterValue(0, &elapsed);
            *(float *)tn->opInline.res->GetWriteDataPtr() = r;
            tn->opInline.res->DataChanged();
        } else {
            cellSample.I() = points;
            elapsedOut.F() = elapsed;
            realTime.F() = elapsed;
            res.F() = r;
            resLocal.F() = r;
        }
        if (opt & kOptExecListed) {
            for (int i = 0; i < kSteady; ++i)
                steady[i]->NativeMarkExecuted(TRUE);
        } else if (!execOwned) {
            for (int i = 0; i < kSteady; ++i)
                steady[i]->NativeMarkExecuted(FALSE);
            execOwned = true;
        }
        if (opt & kOptText) {
            root->NativeEnterSub(text);
            const int result = root->NativeCallFunction(text);
            root->NativeLeaveSub(text, result);
        }
        if (!due) {
            SetPattern(0);
            if (opt & kOptChurn)
                Churn(root);
        } else {
            TakePoint(nextTick, points);
        }
        if (opt & kOptVerify) {
            image = root->NativeImageHash();
            imageValid = true;
        }
        ++ctx->m_NativeStat[kStatCompact];
        return TRUE;
    }

    // The point path: a tick of TimeFactor ms is due.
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

    // DIAG ONLY (BMMO_DIAG_NATIVE_REPEAT): what a steady frame reads and
    // computes, again, right after the frame itself: the same work with
    // everything it touches already loaded.
    float peekSink = 0.0f;
    void Peek(CKBehavior *, float delta) override {
        if (!owned)
            return;
        CKUINTPTR *cell = watching ? cellPtr : array->GetElement(row, col);
        if (!watching && owner->GetLastFrameMessageCount())
            return;
        const float elapsed = tm->m_Time + delta;
        const float r = elapsed - (kept.on ? kept.nextTick : verifyTime.F());
        const int points = cell ? (int)*cell : 0;
        peekSink = r >= 0.0f ? (float)points : r + elapsed;
    }

    // kOptParamApi: the reads the blocks make, the way they make them.
    void ParamReads(float *nextTick) {
        // Get Cell: target, row, column.
        CK_ID id = 0;
        cellInline.target.Read(&id);
        CKObject *obj = ctx->GetObject(id);
        int line = 0, column = 0;
        cellInline.row.Read(&line);
        cellInline.col.Read(&column);
        if (!CKIsChildClassOf(obj, cellInline.targetCid) || ((CKDataArray *)obj)->GetColumnType(column) != CKARRAYTYPE_INT ||
            cellInline.out->GetGUID() != CKPGUID_INT || line != row)
            ++ctx->m_NativeStat[kStatGuardFail];
        // Op: its operation and both operands.
        OpSubtractInline &o = tn->opInline;
        OpSubtractInline::LocalOpStruct *os = (OpSubtractInline::LocalOpStruct *)o.opLocal->GetReadDataPtr();
        float *f1 = o.p1.src ? (float *)o.p1.src->GetReadDataPtr(TRUE) : nullptr;
        float *f2 = o.p2.src ? (float *)o.p2.src->GetReadDataPtr(TRUE) : nullptr;
        if (!os || os->opfct != o.subtractFloat || !f1 || !f2)
            ++ctx->m_NativeStat[kStatGuardFail];
        else
            *nextTick = *f2;
        // Test: the comparison and both operands.
        TestInline &t = tn->testInline;
        int test = 1;
        t.op.Read(&test);
        float val[2] = {0.0f, 0.0f};
        t.operand[0].Read(&val[0]);
        t.operand[1].Read(&val[1]);
        if (test != 6 || val[1] != 0.0f)
            ++ctx->m_NativeStat[kStatGuardFail];
    }
};

} // namespace

BehaviorNative *BindNativeScript(CKBehavior *root) {
    const char *name = root->GetName();
    if (!name)
        return nullptr;
    if (strcmp(name, "Gameplay_Energy") == 0)
        return EnergyRootNative::Bind(root);
    return nullptr;
}
