// BallanceMMO prototype: compiled frames of behaviour graphs (CKContext::m_NativeMode).
//
// A compiled frame replaces CKBehavior::Execute's graph branch for one graph
// in one state: the steady per-frame path the graph takes almost every frame.
// It checks that state first (NativeQuiet + NativeSubsAre + the IOs it relies
// on) and returns FALSE without touching anything when it does not hold, so
// the interpreter runs that frame.  After every sub-behaviour it checks the
// outputs it compiled for; anything else hands the rest of the frame to the
// interpreter (NativeDeopt), which is exact because the compiled frame keeps
// every state in the interpreter's own objects.
//
// Binding (Bind*) checks the graph's structure: prototypes by GUID, the links
// the frame follows, their delays.  Any later structure change drops the plan
// and with it the compiled frame (CKBehavior::PlanInvalidate).

#include "CKBehavior.h"
#include "CKBehaviorIO.h"
#include "CKBehaviorLink.h"
#include "CKContext.h"
#include "CKBehaviorPlan.h"
#include "CKBeObject.h"
#include "CKDataArray.h"
#include "CKParameterIn.h"
#include "CKParameterOut.h"
#include "CKParameterLocal.h"
#include "CKParameterManager.h"
#include "CKParameterOperation.h"

#include <cstdio>
#include <cstring>
#include <vector>

namespace {

const CKGUID kGetCellGuid(0x33b99f51, 0x7d95c45);
const CKGUID kText2DGuid(0x55b29fe, 0x662d5ca0);
const CKGUID kTTTimerGuid(0x6ac67901, 0x7d2a6059);
const CKGUID kSwitchOnMessageGuid(0x1bb23f1d, 0x17ff14b9);
const CKGUID kOpGuid(0x2d5d6d01, 0x6a353eb0);
const CKGUID kTestGuid(0x17d66d26, 0x726b7dec);

// The graph's sub-behaviours in m_SubBehaviors order with the ACTIVE flag each
// must have at the start of a compiled frame.
struct SubState {
    std::vector<CKBehavior *> subs;
    std::vector<CKDWORD> active;

    void Capture(CKBehavior *graph) {
        const int count = graph->GetSubBehaviorCount();
        subs.resize(count);
        active.assign(count, 0);
        for (int i = 0; i < count; ++i)
            subs[i] = graph->GetSubBehavior(i);
    }
    int IndexOf(CKBehavior *sub) const {
        for (size_t i = 0; i < subs.size(); ++i)
            if (subs[i] == sub)
                return (int)i;
        return -1;
    }
    void ExpectActive(CKBehavior *sub) { active[IndexOf(sub)] = CKBEHAVIOR_ACTIVE; }
    CKBOOL Holds(CKBehavior *graph) const {
        return graph->NativeSubsAre(subs.data(), active.data(), (int)subs.size());
    }
};

// The only sub-behaviour of `graph` built from prototype `guid` (nullptr if none or several).
CKBehavior *UniqueSub(CKBehavior *graph, const CKGUID &guid) {
    CKBehavior *found = nullptr;
    const int count = graph->GetSubBehaviorCount();
    for (int i = 0; i < count; ++i) {
        CKBehavior *sub = graph->GetSubBehavior(i);
        if (!sub || !sub->IsUsingFunction() || sub->GetPrototypeGuid() != guid)
            continue;
        if (found)
            return nullptr;
        found = sub;
    }
    return found;
}

// The only sub-graph of `graph` with this name.
CKBehavior *UniqueSubGraph(CKBehavior *graph, const char *name) {
    CKBehavior *found = nullptr;
    const int count = graph->GetSubBehaviorCount();
    for (int i = 0; i < count; ++i) {
        CKBehavior *sub = graph->GetSubBehavior(i);
        if (!sub || sub->IsUsingFunction() || !sub->GetName() || strcmp(sub->GetName(), name) != 0)
            continue;
        if (found)
            return nullptr;
        found = sub;
    }
    return found;
}

// The single link leaving `io` if it goes to input `input` of `target` with
// a delay that is zero (wantDelayed FALSE) or not (TRUE).
CKBehaviorLink *LinkTo(CKBehaviorIO *io, CKBehavior *target, int input, CKBOOL wantDelayed) {
    CKBehaviorLink *link = CKBehavior::NativeOnlyLink(io);
    if (!link || !target || link->GetOutBehaviorIO() != target->GetInput(input))
        return nullptr;
    if ((link->GetInitialActivationDelay() != 0) != (wantDelayed != 0))
        return nullptr;
    return link;
}

BehaviorLinkPlan *UsablePlan(CKBehavior *graph) {
    return graph->NativePlan();
}

// ---- Tier 2: building-block bodies inline ------------------------------------
//
// Each inline body does what the block's own function does on its common path,
// through the same CK calls that have side effects (SetValue, DataChanged, IO
// activation).  Every input it reads has a source that is not an operation
// output, checked at bind and that it is still the source at every frame
// (Holds), so its reads have no side effects: on an uncommon path it can still
// call the block's own function, which then reads them again.

// An input parameter and the real source it had at bind.
struct PinSource {
    CKParameterIn *pin = nullptr;
    CKParameter *src = nullptr;

    CKBOOL Bind(CKParameterIn *p) {
        pin = p;
        if (!p)
            return FALSE;
        src = p->GetRealSource();
        if (src && CKIsChildClassOf(src, CKCID_PARAMETEROUT) && (src->GetObjectFlags() & CK_PARAMETEROUT_PARAMOP))
            return FALSE;
        return TRUE;
    }
    CKBOOL Holds() const { return pin->GetRealSource() == src; }
    // CKParameterIn::GetValue: nothing written without a source.
    void Read(void *buf) const {
        if (src)
            src->GetValue(buf, TRUE);
    }
};

// "Get Cell" (ArrayGetElement): an INT cell into an INT output.
struct GetCellInline {
    CKBehavior *beh = nullptr;
    PinSource target, row, col;
    CK_CLASSID targetCid = 0;
    CKParameterOut *out = nullptr;
    CKBehaviorIO *in = nullptr, *found = nullptr, *notFound = nullptr;

    CKBOOL Bind(CKBehavior *b) {
        beh = b;
        CKContext *ctx = b->GetCKContext();
        if (!CKBehavior::NativeHasFunction(b) || b->GetInputParameterCount() < 2 || b->GetOutputParameterCount() < 1 ||
            b->GetInputCount() != 1 || b->GetOutputCount() != 2)
            return FALSE;
        CKParameterIn *targetPin = b->GetTargetParameter();
        if (!targetPin || !target.Bind(targetPin) || !row.Bind(b->GetInputParameter(0)) || !col.Bind(b->GetInputParameter(1)))
            return FALSE;
        targetCid = ctx->GetParameterManager()->TypeToClassID(targetPin->GetType());
        out = b->GetOutputParameter(0);
        in = b->GetInput(0);
        found = b->GetOutput(0);
        notFound = b->GetOutput(1);
        return out && in && found && notFound;
    }
    CKBOOL Holds() const { return target.Holds() && row.Holds() && col.Holds(); }

    int Run(CKBehavior *graph) {
        // CKBehavior::GetTarget
        CK_ID id = 0;
        target.Read(&id);
        CKObject *obj = beh->GetCKContext()->GetObject(id);
        CKDataArray *array = CKIsChildClassOf(obj, targetCid) ? (CKDataArray *)obj : nullptr;
        if (!array)
            return graph->NativeCallFunction(beh);
        int line = 0, column = 0;
        row.Read(&line);
        col.Read(&column);
        CKUINTPTR *e = array->GetElement(line, column);
        if (!e) {
            in->Activate(FALSE);
            notFound->Activate(TRUE);
            return CKBR_OK;
        }
        if (array->GetColumnType(column) != CKARRAYTYPE_INT || out->GetGUID() != CKPGUID_INT)
            return graph->NativeCallFunction(beh);
        out->SetValue(e);
        in->Activate(FALSE);
        found->Activate(TRUE);
        return CKBR_OK;
    }
};

// "Switch On Message": active, no input, no message this frame.
struct SwitchInline {
    CKBehavior *beh = nullptr;
    CKBehaviorIO *on = nullptr, *off = nullptr;

    CKBOOL Bind(CKBehavior *b) {
        beh = b;
        if (!CKBehavior::NativeHasFunction(b) || b->GetInputCount() != 2)
            return FALSE;
        on = b->GetInput(0);
        off = b->GetInput(1);
        return on && off;
    }
    int Run(CKBehavior *graph) {
        if (on->IsActive() || off->IsActive())
            return graph->NativeCallFunction(beh);
        CKBeObject *beo = beh->GetOwner();
        if (!beo || beo->GetLastFrameMessageCount())
            return graph->NativeCallFunction(beh);
        return CKBR_ACTIVATENEXTFRAME;
    }
};

// "Op" (DoOpera) whose operation is float subtraction (TIME - TIME here).
struct OpSubtractInline {
    struct LocalOpStruct {   // DoOp.cpp A_LocalOpStruct
        CK_PARAMETEROPERATION opfct;
        CKBOOL swap;
    };
    CKBehavior *beh = nullptr;
    PinSource p1, p2;
    CKParameterOut *res = nullptr;
    CKParameterLocal *opLocal = nullptr;
    CK_PARAMETEROPERATION subtractFloat = nullptr;
    CKBehaviorIO *in = nullptr, *out = nullptr;

    CKBOOL Bind(CKBehavior *b) {
        beh = b;
        if (!CKBehavior::NativeHasFunction(b) || b->GetInputParameterCount() < 2 || b->GetLocalParameterCount() < 1)
            return FALSE;
        if (!p1.Bind(b->GetInputParameter(0)) || !p2.Bind(b->GetInputParameter(1)))
            return FALSE;
        res = b->GetOutputParameter(0);
        opLocal = b->GetLocalParameter(0);
        subtractFloat = b->GetCKContext()->GetParameterManager()->GetOperationFunction(
            CKGUID(0x67641171, 0x6499077A), CKPGUID_FLOAT, CKPGUID_FLOAT, CKPGUID_FLOAT);
        in = b->GetInput(0);
        out = b->GetOutput(0);
        return res && opLocal && subtractFloat && in && out;
    }
    CKBOOL Holds() const { return p1.Holds() && p2.Holds(); }

    int Run(CKBehavior *graph) {
        LocalOpStruct *os = (LocalOpStruct *)opLocal->GetReadDataPtr();
        if (!os || os->opfct != subtractFloat || os->swap)
            return graph->NativeCallFunction(beh);
        // CKFloatSubtractFloatFloat (its ReadFloat also sets the module's _p scratch pointer).
        float *f1 = p1.src ? (float *)p1.src->GetReadDataPtr(TRUE) : nullptr;
        const float v1 = f1 ? *f1 : 0.0f;
        float *f2 = p2.src ? (float *)p2.src->GetReadDataPtr(TRUE) : nullptr;
        const float v2 = f2 ? *f2 : 0.0f;
        *(float *)res->GetWriteDataPtr() = v1 - v2;
        res->DataChanged();
        in->Activate(FALSE);
        out->Activate(TRUE);
        return CKBR_OK;
    }
};

// "Test" on numbers (no string operand).
struct TestInline {
    CKBehavior *beh = nullptr;
    PinSource op, operand[2];
    int kind[2] = {0, 0};   // 0 float-derived, 1 bool, 2 other (read as int)
    CKBehaviorIO *in = nullptr, *isTrue = nullptr, *isFalse = nullptr;

    CKBOOL Bind(CKBehavior *b) {
        beh = b;
        if (!CKBehavior::NativeHasFunction(b) || b->GetInputParameterCount() < 3 || b->GetOutputCount() != 2)
            return FALSE;
        if (!op.Bind(b->GetInputParameter(0)) || (op.src && op.src->GetDataSize() != 4))
            return FALSE;
        CKParameterManager *pm = b->GetCKContext()->GetParameterManager();
        for (int a = 0; a < 2; ++a) {
            CKParameterIn *pin = b->GetInputParameter(a + 1);
            if (!operand[a].Bind(pin) || (operand[a].src && operand[a].src->GetDataSize() != 4))
                return FALSE;
            const CKGUID guid = pin->GetGUID();
            if (pm->IsDerivedFrom(guid, CKPGUID_FLOAT))
                kind[a] = 0;
            else if (guid == CKPGUID_STRING)
                return FALSE;
            else
                kind[a] = guid == CKPGUID_BOOL ? 1 : 2;
        }
        in = b->GetInput(0);
        isTrue = b->GetOutput(0);
        isFalse = b->GetOutput(1);
        return in && isTrue && isFalse;
    }
    CKBOOL Holds() const { return op.Holds() && operand[0].Holds() && operand[1].Holds(); }

    int Run(CKBehavior *graph) {
        in->Activate(FALSE);
        int test = 1;   // CKEQUAL
        op.Read(&test);
        float val[2] = {0.0f, 0.0f};
        for (int a = 0; a < 2; ++a) {
            if (kind[a] == 0) {
                operand[a].Read(&val[a]);
            } else {
                int intval = 0;
                operand[a].Read(&intval);
                val[a] = kind[a] == 1 ? (intval ? 1.0f : 0.0f) : (float)intval;
            }
        }
        if (test > 0) {
            CKBOOL k;
            switch (test) {
            case 1: k = val[0] == val[1]; break;
            case 2: k = val[0] != val[1]; break;
            case 3: k = val[0] < val[1]; break;
            case 4: k = val[0] <= val[1]; break;
            case 5: k = val[0] > val[1]; break;
            case 6: k = val[0] >= val[1]; break;
            default: return graph->NativeCallFunction(beh);
            }
            if (k)
                isTrue->Activate(TRUE);
            else
                isFalse->Activate(TRUE);
        }
        return CKBR_OK;
    }
};

// A building block run inline (tier 2): Execute's and ExecuteFunction's
// bookkeeping around the body.
template <class Body>
void RunInline(CKBehavior *graph, CKBehavior *sub, Body &&body) {
    graph->NativeEnterSub(sub);
    const int result = body();
    graph->NativeLeaveSub(sub, result);
}

