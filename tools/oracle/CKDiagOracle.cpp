// DIAG ONLY (BMMO_DIAG_ORACLE): the reCK2 oracle trace.
//
// This file is copied into a Ballanced CK2 source tree by reCK2's
// tools/oracle/apply_oracle_trace.py; it is not part of reCK2's own build. The
// file it writes is described in reCK2's docs/spec/oracle-trace.md. Off unless
// the host calls CKContext::DiagOracleEnable.
//
// For every root script (a behaviour without a parent) and every
// CKBehavior::Execute on it, the trace has one record: what changed in the
// root's graph state mirror (reCK2 docs/spec/graph-bytecode.md section 8.2)
// since its last execution, every building-block function call with its
// return value and the mirror items it changed, and what the whole execution
// changed. The structure of a root is written when it is first executed and
// again before any execution at which it differs from the last one written.
// Each record also carries the frame time the blocks read
// (CKBehaviorContext::DeltaTime), and each block call the values it can read
// from outside the root's walk and, for a message receiver, the types of the
// messages its owner received last frame.
//
// Frame records (lines outside the records, written when they happen): where
// each CKContext::Process begins, the behaviour manager's pass and its end,
// the next-frame table the pass reads, the object list and the objects'
// script lists when they change, the scripts the pass executes in order, and
// the writes of state bits a mirror holds made outside a record
// (CKBehavior::Activate, the activation pass, CKScene::ActivateScript, the
// message manager waking a waiting block), with the part of the frame they
// happen in and the messages sent and delivered.
//
// Debug plan (BMMO_DIAG_PLAN, CKDiagOracle::RunPlan): pushes at given ticks
// that a quiet run never makes (a score, a life gained, a life lost, game
// over), done as the BML+ mod DebugUtilities does them (lives=N, which the mod
// does not have, like its score).

#include "CKContext.h"
#include "CKBehavior.h"
#include "CKBehaviorIO.h"
#include "CKBehaviorLink.h"
#include "CKBehaviorManager.h"
#include "CKBehaviorPrototype.h"
#include "CKBeObject.h"
#include "CKDataArray.h"
#include "CKMessage.h"
#include "CKMessageManager.h"
#include "CKGlobals.h"
#include "CKParameter.h"
#include "CKParameterIn.h"
#include "CKParameterOut.h"
#include "CKParameterLocal.h"
#include "CKParameterOperation.h"
#include "CKParameterManager.h"
#include "CKTimeManager.h"

#include <algorithm>
#include <atomic>
#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace {

// State-bit masks of the two flag words (graph-bytecode.md section 2, the flag
// split; reCK2 include/reck2/program/flags.hpp). The mirror holds only state
// bits; the structure only program bits.
const CKDWORD kBehaviorState = 0x90F00041;  // ACTIVE, WAITSFORMESSAGE, RESERVED0, EXECUTEDLASTFRAME, next-frame bits, LAUNCHEDONCE
const CKDWORD kIoState = 0x40000000;        // CK_BEHAVIORIO_ACTIVE
const CKDWORD kLinkState = 0x20000000;      // CK_BEHAVIORLINK_ACTIVATEDLASTFRAME
const CKDWORD kParamInState = 0x01000000;   // CK_PARAMETERIN_DISABLED
const CKDWORD kParamState = 0x09000000;     // CK_PARAMETEROUT_DISABLED | CK_PARAMETEROUT_DELETEAFTERUSE

// Mirror item kinds (reCK2 include/reck2/state/mirror.hpp ItemKind).
enum : unsigned char {
    kFlags = 0, kInIo = 1, kOutIo = 2, kLocal = 3, kOut = 4, kLink = 5, kOpOut = 6, kBook = 7,
    kParamIn = 8, kTarget = 9, kOpIn = 10
};

// Parameter types whose value is a host pointer or a raw buffer: the trace
// gives such a value only as its state bits and its length (n1-core.md S8).
// A type derived from one of these counts too.
const CKGUID kOpaqueTypes[] = {
    CKPGUID_POINTER, CKPGUID_VOIDBUF, CKPGUID_STATECHUNK, CKPGUID_OBJECTARRAY, CKPGUID_2DCURVE,
    CKPGUID_COPYDEPENDENCIES, CKPGUID_DELETEDEPENDENCIES, CKPGUID_REPLACEDEPENDENCIES, CKPGUID_SAVEDEPENDENCIES,
};

struct Item {
    unsigned char kind;
    const void *ptr;     // the entry at this position (null for an empty slot); only compared, never followed
    unsigned off, len;   // value bytes in Mirror::bytes
};

struct Mirror {
    std::vector<Item> items;
    std::vector<unsigned char> bytes;
    void clear() { items.clear(); bytes.clear(); }
};

bool SameLayout(const Mirror &a, const Mirror &b) {
    if (a.items.size() != b.items.size()) return false;
    for (size_t i = 0; i < a.items.size(); ++i)
        if (a.items[i].kind != b.items[i].kind || a.items[i].ptr != b.items[i].ptr) return false;
    return true;
}

bool SameValue(const Mirror &a, const Mirror &b, size_t i) {
    const Item &x = a.items[i], &y = b.items[i];
    return x.len == y.len && (x.len == 0 || memcmp(&a.bytes[x.off], &b.bytes[y.off], x.len) == 0);
}

void AppendHex(std::string &out, const unsigned char *p, unsigned n) {
    static const char digits[] = "0123456789abcdef";
    if (!n) { out += '-'; return; }
    for (unsigned i = 0; i < n; ++i) { out += digits[p[i] >> 4]; out += digits[p[i] & 15]; }
}

void AppendF(std::string &out, const char *fmt, ...) {
    char buf[256];
    va_list ap;
    va_start(ap, fmt);
    const int n = vsnprintf(buf, sizeof(buf), fmt, ap);
    va_end(ap);
    if (n > 0) out.append(buf, (size_t)std::min(n, (int)sizeof(buf) - 1));
}

// A name: "-" for NULL, else quoted with every byte outside 0x21-0x7E, '%'
// and '"' written as %XX.
void AppendName(std::string &out, const char *name) {
    if (!name) { out += '-'; return; }
    out += '"';
    for (const unsigned char *p = (const unsigned char *)name; *p; ++p) {
        if (*p < 0x21 || *p > 0x7E || *p == '%' || *p == '"') AppendF(out, "%%%02X", *p);
        else out += (char)*p;
    }
    out += '"';
}

void AppendGuid(std::string &out, CKGUID g) { AppendF(out, "%08x:%08x", (unsigned)g.d1, (unsigned)g.d2); }

CKDWORD FloatBits(float f) {
    CKDWORD v;
    memcpy(&v, &f, 4);
    return v;
}

struct Root {
    int num = 0;
    CK_ID id = 0;
    CKBehavior *beh = nullptr;   // only compared, never followed after the root is gone
    long long execs = 0;
    std::string structure;       // the structure text of the last struct block (or the last comparison)
    bool hasStruct = false;
    Mirror post;                 // the mirror after the last complete execution
    bool hasPost = false;
    bool force = false;          // the next record must start with a full structure and mirror
    bool dropped = false;
    bool open = false;
};

struct Open {
    Root *root;
    CKBehavior *beh;
    long long seq;
    std::string buf;
    std::string startStruct;
    std::unordered_set<const void *> walk;   // the entries of startStruct (only compared, never followed)
    CKDWORD dt = 0;                          // the bits of DeltaTime when the record began
    std::string callExtra;                   // the lines of the open block call that follow its call line
    int extraReads = 0, extraMessages = 0, extraTimes = 0;   // ... by kind, counted when written
    Mirror pre, cur, tmp;
    Mirror recon;     // pre with every recorded call change applied: what the records say so far
    int depth = 0;    // block calls open in this record (only depth 0 -> 1 is recorded)
    int calls = 0;
    bool broken = false;
    int dropRoot = -1;  // the root number to drop after this record's end line
};

// One step of the debug plan (BMMO_DIAG_PLAN, CKDiagOracle::RunPlan).
struct PlanStep {
    unsigned tick;
    std::string action;   // score, lives, lifeup or kill
    int value;            // score's or lives' N
    bool done;
};

// A plan that cannot be carried out stops the run: its trace would not be the one asked for.
[[noreturn]] void PlanError(const std::string &what) {
    fprintf(stderr, "oracle plan: %s\n", what.c_str());
    fflush(stderr);
    std::_Exit(2);
}

// "tick:action[=value];..." with the actions score=N, lives=N, lifeup and kill.
std::vector<PlanStep> ParsePlan(const char *text) {
    std::vector<PlanStep> plan;
    const std::string s = text ? text : "";
    for (size_t pos = 0; pos < s.size();) {
        size_t end = s.find(';', pos);
        if (end == std::string::npos) end = s.size();
        const std::string item = s.substr(pos, end - pos);
        pos = end + 1;
        PlanStep step{0, "", 0, false};
        char action[16] = {};
        int n = 0, m = 0;
        bool ok = sscanf(item.c_str(), "%u:%15[a-z]%n", &step.tick, action, &n) == 2;
        step.action = action;
        const char *rest = item.c_str() + n;
        if (ok && (step.action == "score" || step.action == "lives"))
            ok = sscanf(rest, "=%d%n", &step.value, &m) == 1 && rest[m] == '\0';
        else
            ok = ok && (step.action == "lifeup" || step.action == "kill") && *rest == '\0';
        if (!ok) PlanError("bad step \"" + item + "\" (tick:score=N, tick:lives=N, tick:lifeup or tick:kill)");
        plan.push_back(step);
    }
    return plan;
}

}  // namespace

// Friend of CKBehavior, CKBehaviorIO and CKBehaviorLink (the patch adds the declarations).
struct CKDiagOracle {
    CKContext *ctx = nullptr;
    FILE *f = nullptr;
    std::map<CK_ID, Root> roots;
    std::vector<Open> stack;
    std::vector<size_t> callRecords;   // per open block call: the record count when it began
    std::unordered_set<CKParameterTypeDesc *> typesWritten;
    std::unordered_map<CKParameterTypeDesc *, bool> opaque;
    int nextRoot = 0;
    int maxIteration = -1;   // the behaviour manager's iteration limit last written
    long long seq = 0;
    long long nExecs = 0, nCalls = 0, nRewrites = 0, nBreaks = 0, nEdited = 0, nDrops = 0, nGone = 0, nUntraced = 0;
    long long nReads = 0, nMessages = 0, nCallTimes = 0;

    // frame records
    std::vector<CK_ID> pass;                          // the scripts this frame's pass executed, in order
    std::vector<std::pair<CK_ID, int>> table;         // the next-frame table, as ManageObjectsActivity reads it
    std::vector<std::pair<CK_ID, int>> objectsWritten;   // the object list last written: CK_ID, priority
    std::map<CK_ID, std::vector<CK_ID>> scriptsWritten;  // per object, its script list last written
    // The part of the frame, cut at the hook points: "pre" (from the behaviour
    // manager's PreProcess on), "pass" (from its pass, after
    // ManageObjectsActivity, until the first executed script), "loop" (from
    // there to the end of the loop), "post" (from there to the end of
    // CKContext::Process), "host" (until the next frame: outside Process, and
    // the PreProcess of managers that run before the behaviour manager's).
    const char *phase = "host";
    long long nFrames = 0, nFlags = 0, nObjNext = 0, nSends = 0, nDelivers = 0;

    // scratch for the walks
    std::unordered_set<CKBehavior *> reached;
    std::vector<std::pair<const void *, char>> entries;
    std::unordered_map<const void *, int> numbers;
    std::vector<CKObject *> externals;
    std::unordered_set<CKObject *> externalSet;
    std::vector<CKParameterTypeDesc *> typesSeen;

    bool IsOpaque(CKParameterTypeDesc *t);
    void Walk(CKBehavior *root, Mirror &m);
    void WalkBehavior(CKBehavior *b, Mirror &m);
    void PushU32(Mirror &m, CKDWORD v) { for (int i = 0; i < 4; ++i) m.bytes.push_back((unsigned char)(v >> (8 * i))); }
    void Begin(Mirror &m, unsigned char kind, const void *ptr) { m.items.push_back({kind, ptr, (unsigned)m.bytes.size(), 0}); }
    void End(Mirror &m) { m.items.back().len = (unsigned)m.bytes.size() - m.items.back().off; }
    void ParamItem(Mirror &m, unsigned char kind, CKParameter *p);
    void ParamInItem(Mirror &m, unsigned char kind, CKParameterIn *p);

    void Structure(CKBehavior *root, std::string &out);
    void Collect(CKBehavior *b);
    void Add(const void *p, char type) { if (p && numbers.emplace(p, (int)entries.size()).second) entries.push_back({p, type}); }
    void Ref(std::string &out, CKObject *o);
    void RefList(std::string &out, const char *key, XSObjectPointerArray &list);
    void RefList(std::string &out, const char *key, XObjectPointerArray &list);
    void Type(std::string &out, CKParameterTypeDesc *t, CKGUID g);
    void Common(std::string &out, CKObject *o, CKDWORD programFlags);

    void CallLines(Open &x, CKBehavior *b);
    void ReadLine(Open &x, CKObject *o, std::vector<CKObject *> &seen);

    void WriteMirror(std::string &out, const char *tag, const Mirror &m);
    void WriteDiff(std::string &out, char tag, const Mirror &from, const Mirror &to, Mirror *recon = nullptr);
    void WriteTypes();
    void WriteFinal(Root &r, const char *how);
    void Break(Open &x, const char *reason);
    void Finish(bool returned, int result);
    Root *Find(CKBehavior *beh);
    unsigned Tick();

    std::vector<PlanStep> plan;   // BMMO_DIAG_PLAN
    void RunPlan();
    CKObject *Named(const char *name, CK_CLASSID cid);

    void In(std::string &out);
    void Lists();
    void Write(const std::string &out) { fwrite(out.data(), 1, out.size(), f); }
};

bool CKDiagOracle::IsOpaque(CKParameterTypeDesc *t) {
    if (!t) return false;
    auto it = opaque.find(t);
    if (it != opaque.end()) return it->second;
    CKParameterManager *pm = ctx->GetParameterManager();
    bool v = false;
    for (const CKGUID &g : kOpaqueTypes)
        if (t->Guid == g || pm->IsDerivedFrom(t->Guid, g)) v = true;
    opaque[t] = v;
    return v;
}

// Item values of graph-bytecode.md section 8.2, kinds 3, 4, 6: the u32 state
// bits, then the value bytes (CKParameter::m_Buffer, m_Size), read without
// update so no operation runs. An opaque type gives the length instead.
void CKDiagOracle::ParamItem(Mirror &m, unsigned char kind, CKParameter *p) {
    Begin(m, kind, p);
    if (p) {
        PushU32(m, p->GetObjectFlags() & kParamState);
        const int size = p->GetDataSize();
        if (IsOpaque(p->GetParameterType())) {
            PushU32(m, (CKDWORD)size);
        } else {
            const unsigned char *data = (const unsigned char *)p->GetReadDataPtr(FALSE);
            if (data && size > 0) m.bytes.insert(m.bytes.end(), data, data + size);
        }
    }
    End(m);
}

void CKDiagOracle::ParamInItem(Mirror &m, unsigned char kind, CKParameterIn *p) {
    Begin(m, kind, p);
    if (p) PushU32(m, p->GetObjectFlags() & kParamInState);
    End(m);
}

// Position of the first `p` in `list`, 0xFFFFFFFF when it is not there.
static_assert(sizeof(CKDWORD) == 4, "u32");
template <class List> static CKDWORD PositionIn(List &list, const void *p) {
    for (int i = 0; i < list.Size(); ++i)
        if ((const void *)list[i] == p) return (CKDWORD)i;
    return 0xFFFFFFFF;
}

// The walk of graph-bytecode.md section 8.2 (reCK2 src/state/mirror.cpp),
// step by step: each behaviour once (the root counts as reached), empty slots
// as empty items, the graph part only when there is m_GraphData.
void CKDiagOracle::WalkBehavior(CKBehavior *b, Mirror &m) {
    Begin(m, kFlags, b); PushU32(m, b->m_Flags & kBehaviorState); End(m);
    for (int i = 0; i < b->m_InputArray.Size(); ++i) {
        CKBehaviorIO *io = (CKBehaviorIO *)b->m_InputArray[i];
        Begin(m, kInIo, io); if (io) PushU32(m, io->GetObjectFlags() & kIoState); End(m);
    }
    for (int i = 0; i < b->m_OutputArray.Size(); ++i) {
        CKBehaviorIO *io = (CKBehaviorIO *)b->m_OutputArray[i];
        Begin(m, kOutIo, io); if (io) PushU32(m, io->GetObjectFlags() & kIoState); End(m);
    }
    for (int i = 0; i < b->m_LocalParameter.Size(); ++i) ParamItem(m, kLocal, (CKParameter *)b->m_LocalParameter[i]);
    for (int i = 0; i < b->m_OutParameter.Size(); ++i) ParamItem(m, kOut, (CKParameter *)b->m_OutParameter[i]);
    for (int i = 0; i < b->m_InParameter.Size(); ++i) ParamInItem(m, kParamIn, (CKParameterIn *)b->m_InParameter[i]);
    if (b->m_InputTargetParam) ParamInItem(m, kTarget, (CKParameterIn *)ctx->GetObject(b->m_InputTargetParam));
    BehaviorGraphData *g = b->m_GraphData;
    if (!g) return;
    for (int i = 0; i < g->m_SubBehaviorLinks.Size(); ++i) {
        CKBehaviorLink *l = (CKBehaviorLink *)g->m_SubBehaviorLinks[i];
        Begin(m, kLink, l);
        if (l) {
            const unsigned short countdown = (unsigned short)(short)l->GetActivationDelay();
            m.bytes.push_back((unsigned char)countdown);
            m.bytes.push_back((unsigned char)(countdown >> 8));
            PushU32(m, l->GetOldFlags());
            PushU32(m, l->GetObjectFlags() & kLinkState);
        }
        End(m);
    }
    Begin(m, kBook, b);
    PushU32(m, (CKDWORD)g->m_Links.Size());
    for (int i = 0; i < g->m_Links.Size(); ++i) PushU32(m, PositionIn(g->m_SubBehaviorLinks, g->m_Links[i]));
    PushU32(m, (CKDWORD)g->m_BehaviorIteratorIndex);
    for (int i = 0; i < (int)g->m_BehaviorIteratorIndex; ++i) PushU32(m, PositionIn(g->m_SubBehaviors, g->m_BehaviorIterators[i]));
    End(m);
    for (int i = 0; i < g->m_Operations.Size(); ++i) {
        CKParameterOperation *op = (CKParameterOperation *)g->m_Operations[i];
        if (!op) {
            Begin(m, kOpOut, nullptr); End(m);
            Begin(m, kOpIn, nullptr); End(m);
            Begin(m, kOpIn, nullptr); End(m);
            continue;
        }
        ParamItem(m, kOpOut, op->GetOutParameter());
        ParamInItem(m, kOpIn, op->GetInParameter1());
        ParamInItem(m, kOpIn, op->GetInParameter2());
    }
    for (int i = 0; i < g->m_SubBehaviors.Size(); ++i) {
        CKBehavior *sub = (CKBehavior *)g->m_SubBehaviors[i];
        if (sub && reached.insert(sub).second) WalkBehavior(sub, m);
    }
}

void CKDiagOracle::Walk(CKBehavior *root, Mirror &m) {
    m.clear();
    reached.clear();
    reached.insert(root);
    WalkBehavior(root, m);
}

// ---- structure -----------------------------------------------------------------
// One line per entry in the order the walk meets them (each entry once), then
// one line per object outside the walk that an entry refers to.

void CKDiagOracle::Collect(CKBehavior *b) {
    Add(b, 'B');
    for (int i = 0; i < b->m_InputArray.Size(); ++i) Add(b->m_InputArray[i], 'I');
    for (int i = 0; i < b->m_OutputArray.Size(); ++i) Add(b->m_OutputArray[i], 'I');
    for (int i = 0; i < b->m_LocalParameter.Size(); ++i) Add(b->m_LocalParameter[i], 'l');
    for (int i = 0; i < b->m_OutParameter.Size(); ++i) Add(b->m_OutParameter[i], 'o');
    for (int i = 0; i < b->m_InParameter.Size(); ++i) Add(b->m_InParameter[i], 'i');
    if (b->m_InputTargetParam) Add(ctx->GetObject(b->m_InputTargetParam), 'i');
    BehaviorGraphData *g = b->m_GraphData;
    if (!g) return;
    for (int i = 0; i < g->m_SubBehaviorLinks.Size(); ++i) Add(g->m_SubBehaviorLinks[i], 'L');
    for (int i = 0; i < g->m_Operations.Size(); ++i) {
        CKParameterOperation *op = (CKParameterOperation *)g->m_Operations[i];
        if (!op) continue;
        Add(op, 'O');
        Add(op->GetOutParameter(), 'o');
        Add(op->GetInParameter1(), 'i');
        Add(op->GetInParameter2(), 'i');
    }
    for (int i = 0; i < g->m_SubBehaviors.Size(); ++i) {
        CKBehavior *sub = (CKBehavior *)g->m_SubBehaviors[i];
        if (sub && reached.insert(sub).second) Collect(sub);
    }
}

// "#n" for an entry of this structure, "x<CK_ID>" for an object outside it,
// "0" for NULL.
void CKDiagOracle::Ref(std::string &out, CKObject *o) {
    if (!o) { out += '0'; return; }
    auto it = numbers.find(o);
    if (it != numbers.end()) { AppendF(out, "#%d", it->second); return; }
    AppendF(out, "x%u", (unsigned)o->GetID());
    if (externalSet.insert(o).second) externals.push_back(o);
}

void CKDiagOracle::RefList(std::string &out, const char *key, XSObjectPointerArray &list) {
    AppendF(out, "\t%s=", key);
    if (!list.Size()) { out += '-'; return; }
    for (int i = 0; i < list.Size(); ++i) { if (i) out += ','; Ref(out, list[i]); }
}

void CKDiagOracle::RefList(std::string &out, const char *key, XObjectPointerArray &list) {
    AppendF(out, "\t%s=", key);
    if (!list.Size()) { out += '-'; return; }
    for (int i = 0; i < list.Size(); ++i) { if (i) out += ','; Ref(out, list[i]); }
}

void CKDiagOracle::Type(std::string &out, CKParameterTypeDesc *t, CKGUID g) {
    out += "\ttype=";
    AppendGuid(out, g);
    if (t && std::find(typesSeen.begin(), typesSeen.end(), t) == typesSeen.end()) typesSeen.push_back(t);
}

void CKDiagOracle::Common(std::string &out, CKObject *o, CKDWORD programFlags) {
    AppendF(out, "\tid=%u\tname=", (unsigned)o->GetID());
    AppendName(out, o->GetName());
    AppendF(out, "\toflags=%08x", (unsigned)programFlags);
}

void CKDiagOracle::Structure(CKBehavior *root, std::string &out) {
    entries.clear(); numbers.clear(); externals.clear(); externalSet.clear(); typesSeen.clear();
    reached.clear();
    reached.insert(root);
    Collect(root);
    for (size_t n = 0; n < entries.size(); ++n) {
        CKObject *o = (CKObject *)entries[n].first;
        switch (entries[n].second) {
        case 'B': {
            CKBehavior *b = (CKBehavior *)o;
            AppendF(out, "B\t#%d", (int)n);
            Common(out, b, b->GetObjectFlags());
            const char *kind = b->m_GraphData ? "graph" : b->m_BlockData ? "function" : "none";
            AppendF(out, "\tkind=%s\tflags=%08x\tprio=%d\tcclass=%d\towner=%u\tparent=", kind,
                    (unsigned)(b->m_Flags & ~kBehaviorState), b->m_Priority, (int)b->m_CompatibleClassID, (unsigned)b->m_Owner);
            Ref(out, ctx->GetObject(b->m_BehParent));
            out += "\ttarget=";
            if (b->m_InputTargetParam) {
                CKObject *t = ctx->GetObject(b->m_InputTargetParam);
                if (t) Ref(out, t); else out += "stale";
            } else out += '0';
            BehaviorBlockData *d = b->m_BlockData;
            out += "\tproto=";
            AppendGuid(out, d ? d->m_Guid : CKGUID());
            AppendF(out, "\tver=%x", d ? (unsigned)d->m_Version : 0u);
            // Which function the block calls (CKBehavior::ExecuteFunction calls
            // nothing when there is none): its prototype's, none, or another
            // one set with SetFunction ("host").
            CKBehaviorPrototype *proto = d ? CKGetPrototypeFromGuid(d->m_Guid) : nullptr;
            const char *fn = !d || !d->m_Function ? "none" : proto && proto->GetFunction() == d->m_Function ? "proto" : "host";
            const char *cb = !d || !d->m_Callback ? "none" : proto && proto->GetBehaviorCallbackFct() == d->m_Callback ? "proto" : "host";
            AppendF(out, "\tfn=%s\tcb=%s\tcbmask=%x", fn, cb, d ? (unsigned)d->m_CallbackMask : 0u);
            RefList(out, "in", b->m_InputArray);
            RefList(out, "out", b->m_OutputArray);
            RefList(out, "pin", b->m_InParameter);
            RefList(out, "pout", b->m_OutParameter);
            RefList(out, "loc", b->m_LocalParameter);
            if (BehaviorGraphData *g = b->m_GraphData) {
                RefList(out, "subs", g->m_SubBehaviors);
                RefList(out, "links", g->m_SubBehaviorLinks);
                RefList(out, "ops", g->m_Operations);
            } else {
                out += "\tsubs=-\tlinks=-\tops=-";
            }
            break;
        }
        case 'I': {
            CKBehaviorIO *io = (CKBehaviorIO *)o;
            AppendF(out, "I\t#%d", (int)n);
            Common(out, io, io->GetObjectFlags() & ~kIoState);
            out += "\towner=";
            Ref(out, io->m_OwnerBehavior);
            RefList(out, "links", io->m_Links);
            break;
        }
        case 'L': {
            CKBehaviorLink *l = (CKBehaviorLink *)o;
            AppendF(out, "L\t#%d", (int)n);
            Common(out, l, l->GetObjectFlags() & ~kLinkState);
            out += "\tstart=";
            Ref(out, l->GetInBehaviorIO());
            out += "\tend=";
            Ref(out, l->GetOutBehaviorIO());
            AppendF(out, "\tdelay=%d", l->GetInitialActivationDelay());
            break;
        }
        case 'i': {
            CKParameterIn *p = (CKParameterIn *)o;
            AppendF(out, "Pi\t#%d", (int)n);
            Common(out, p, p->GetObjectFlags() & ~kParamInState);
            Type(out, ctx->GetParameterManager()->GetParameterTypeDescription(p->GetGUID()), p->GetGUID());
            out += "\towner=";
            Ref(out, p->GetOwner());
            out += "\tsource=";
            if (p->GetSharedSource()) Ref(out, p->GetSharedSource());
            else Ref(out, p->GetDirectSource());
            break;
        }
        case 'o':
        case 'l': {
            CKParameter *p = (CKParameter *)o;
            const bool isOut = p->GetClassID() == CKCID_PARAMETEROUT;
            AppendF(out, "%s\t#%d", isOut ? "Po" : "Pl", (int)n);
            Common(out, p, p->GetObjectFlags() & ~kParamState);
            Type(out, p->GetParameterType(), p->GetGUID());
            out += "\towner=";
            Ref(out, p->GetOwner());
            if (isOut) {
                CKParameterOut *po = (CKParameterOut *)p;
                out += "\tdests=";
                if (!po->GetDestinationCount()) out += '-';
                for (int k = 0; k < po->GetDestinationCount(); ++k) { if (k) out += ','; Ref(out, po->GetDestination(k)); }
            }
            break;
        }
        case 'O': {
            CKParameterOperation *op = (CKParameterOperation *)o;
            AppendF(out, "O\t#%d", (int)n);
            Common(out, op, op->GetObjectFlags());
            out += "\top=";
            AppendGuid(out, op->GetOperationGuid());
            out += "\tin1=";
            Ref(out, op->GetInParameter1());
            out += "\tin2=";
            Ref(out, op->GetInParameter2());
            out += "\tout=";
            Ref(out, op->GetOutParameter());
            out += "\towner=";
            Ref(out, op->GetOwner());
            break;
        }
        }
        out += '\n';
    }
    for (size_t k = 0; k < externals.size(); ++k) {
        CKObject *o = externals[k];
        AppendF(out, "X\tx%u\tclass=%d\tname=", (unsigned)o->GetID(), (int)o->GetClassID());
        AppendName(out, o->GetName());
        // A parameter's type, which a reader cannot learn from any walk when
        // no root's walk has the object.
        if (o->GetClassID() == CKCID_PARAMETERIN) {
            CKParameterIn *p = (CKParameterIn *)o;
            Type(out, ctx->GetParameterManager()->GetParameterTypeDescription(p->GetGUID()), p->GetGUID());
        } else if (CKIsChildClassOf(o, CKCID_PARAMETER)) {
            CKParameter *p = (CKParameter *)o;
            Type(out, p->GetParameterType(), p->GetGUID());
        }
        out += '\n';
    }
}

// ---- what a block call reads from outside the record ----------------------------

// One `s` line: an object a call can read that the root's walk does not have,
// with its value when the call begins, encoded as its mirror item would be
// (the state bits of an input parameter; the state bits and value bytes, or
// the length for an opaque type, of an output or local parameter).
void CKDiagOracle::ReadLine(Open &x, CKObject *o, std::vector<CKObject *> &seen) {
    if (!o || x.walk.count(o) || std::find(seen.begin(), seen.end(), o) != seen.end()) return;
    seen.push_back(o);
    Mirror m;
    if (o->GetClassID() == CKCID_PARAMETERIN) ParamInItem(m, kParamIn, (CKParameterIn *)o);
    else ParamItem(m, kOut, (CKParameter *)o);
    AppendF(x.callExtra, "s\t%u\t", (unsigned)o->GetID());
    AppendHex(x.callExtra, m.bytes.data(), (unsigned)m.bytes.size());
    x.callExtra += '\n';
    ++x.extraReads;
}

// The lines that follow a block call's `call` line, taken when the call
// begins: the frame time when it is not the record's; every object the call
// can read outside the root's walk (`s`): each input parameter, the shared
// chain CKParameterIn::GetRealSource walks from it and its real source, and,
// for a real source that is an operation's output, the same for the
// operation's two inputs (the read evaluates the operation, whose function
// reads its inputs this way); and for a message receiver
// (CKBEHAVIOR_MESSAGERECEIVER), the types of the messages its owner received
// last frame (`msg`; CKBeObject::GetLastFrameMessage). Values are read
// without update, so no operation runs.
void CKDiagOracle::CallLines(Open &x, CKBehavior *b) {
    x.callExtra.clear();
    x.extraReads = x.extraMessages = x.extraTimes = 0;
    const CKDWORD dt = FloatBits(ctx->m_BehaviorContext.DeltaTime);
    if (dt != x.dt) {
        x.callExtra += "dt\t";
        AppendHex(x.callExtra, (const unsigned char *)&dt, 4);
        x.callExtra += '\n';
        ++x.extraTimes;
    }
    std::vector<CKParameterIn *> inputs;
    for (int i = 0; i < b->m_InParameter.Size(); ++i)
        if (b->m_InParameter[i]) inputs.push_back((CKParameterIn *)b->m_InParameter[i]);
    std::vector<CKObject *> seen, ops;
    for (size_t i = 0; i < inputs.size(); ++i) {
        CKParameterIn *p = inputs[i];
        for (int steps = 0; p && steps < 1000; ++steps) {
            ReadLine(x, p, seen);
            p = p->GetSharedSource();
        }
        CKParameter *source = inputs[i]->GetRealSource();
        if (!source) continue;
        ReadLine(x, source, seen);
        CKObject *owner = source->GetClassID() == CKCID_PARAMETEROUT ? source->GetOwner() : nullptr;
        if (!owner || owner->GetClassID() != CKCID_PARAMETEROPERATION) continue;
        if (std::find(ops.begin(), ops.end(), owner) != ops.end()) continue;
        ops.push_back(owner);
        CKParameterOperation *op = (CKParameterOperation *)owner;
        if (op->GetInParameter1()) inputs.push_back(op->GetInParameter1());
        if (op->GetInParameter2()) inputs.push_back(op->GetInParameter2());
    }
    if (b->m_Flags & CKBEHAVIOR_MESSAGERECEIVER) {
        CKBeObject *owner = b->GetOwner();
        const int n = owner ? owner->GetLastFrameMessageCount() : 0;
        AppendF(x.callExtra, "msg\t%u\t", owner ? (unsigned)owner->GetID() : 0u);
        if (!n) x.callExtra += '-';
        for (int i = 0; i < n; ++i) {
            CKMessage *msg = owner->GetLastFrameMessage(i);
            AppendF(x.callExtra, i ? ",%d" : "%d", msg ? (int)msg->GetMsgType() : -1);
        }
        x.callExtra += '\n';
        ++x.extraMessages;
    }
}

// ---- writing -------------------------------------------------------------------

void CKDiagOracle::WriteTypes() {
    std::string out;
    for (CKParameterTypeDesc *t : typesSeen) {
        if (!typesWritten.insert(t).second) continue;
        out += "type\t";
        AppendGuid(out, t->Guid);
        out += "\tname=";
        AppendName(out, t->TypeName.Str());
        AppendF(out, "\tsize=%d\tflags=%x\tderived=", t->DefaultSize, (unsigned)t->dwFlags);
        AppendGuid(out, t->DerivedFrom);
        AppendF(out, "\topaque=%d\tindex=%d\n", IsOpaque(t) ? 1 : 0, (int)ctx->GetParameterManager()->ParameterGuidToType(t->Guid));
    }
    if (!out.empty()) fwrite(out.data(), 1, out.size(), f);
}

void CKDiagOracle::WriteMirror(std::string &out, const char *tag, const Mirror &m) {
    AppendF(out, "%s\t%u\n", tag, (unsigned)m.items.size());
    for (size_t i = 0; i < m.items.size(); ++i) {
        AppendF(out, "m\t%u\t%u\t", (unsigned)i, (unsigned)m.items[i].kind);
        AppendHex(out, m.bytes.data() + m.items[i].off, m.items[i].len);
        out += '\n';
    }
    out += "endmirror\n";
}

// Lines for the items whose value in `to` differs from `from`. With `recon`,
// each such item also gets the new value there.
void CKDiagOracle::WriteDiff(std::string &out, char tag, const Mirror &from, const Mirror &to, Mirror *recon) {
    for (size_t i = 0; i < to.items.size(); ++i) {
        if (SameValue(from, to, i)) continue;
        const Item &it = to.items[i];
        AppendF(out, "%c\t%u\t", tag, (unsigned)i);
        AppendHex(out, to.bytes.data() + it.off, it.len);
        out += '\n';
        if (recon) {
            recon->items[i].off = (unsigned)recon->bytes.size();
            recon->items[i].len = it.len;
            recon->bytes.insert(recon->bytes.end(), to.bytes.begin() + it.off, to.bytes.begin() + it.off + it.len);
        }
    }
}

void CKDiagOracle::WriteFinal(Root &r, const char *how) {
    if (r.dropped) return;
    std::string out;
    AppendF(out, "final\t%d\t%s\n", r.num, r.hasPost ? how : "none");
    if (r.hasPost) WriteMirror(out, "mirror", r.post);
    fwrite(out.data(), 1, out.size(), f);
}

// The record cannot be compared from here on: a `break` line at this point of
// the record, and nothing more but its `end`.
void CKDiagOracle::Break(Open &x, const char *reason) {
    if (x.broken) return;
    x.broken = true;
    ++nBreaks;
    AppendF(x.buf, "break\t%s\n", reason);
}

// Closes the top record and writes it. `returned` is false for a record whose
// Execute never reached its end hook: an exception unwound it and was caught
// further out (CKBehavior::ExecuteFunction catches every exception of a block
// function).
void CKDiagOracle::Finish(bool returned, int result) {
    Open x = std::move(stack.back());
    stack.pop_back();
    Root *r = x.root;
    if (r) r->open = false;
    if (!returned) Break(x, "the execution left Execute without passing its end");
    if (!x.broken) {
        Walk(x.beh, x.tmp);
        if (!SameLayout(x.pre, x.tmp)) {
            Break(x, "the structure changed outside the block calls");
        } else {
            // Against what the records say so far (pre and the call changes),
            // so that applying every line of the record gives the post state.
            WriteDiff(x.buf, 'p', x.recon, x.tmp);
            std::string endStruct;
            Structure(x.beh, endStruct);
            WriteTypes();
            if (endStruct != x.startStruct) {
                x.buf += "edited\n";
                ++nEdited;
                if (r) r->force = true;
            }
            if (r) { r->post = std::move(x.tmp); r->hasPost = true; }
        }
    }
    if (x.broken && r) { r->force = true; r->hasPost = false; }
    if (returned) AppendF(x.buf, "end\t%x\n", (unsigned)result);
    else x.buf += "end\t-\n";
    if (x.dropRoot >= 0) AppendF(x.buf, "drop\t%d\tthe script ran again inside its own execution\n", x.dropRoot);
    fwrite(x.buf.data(), 1, x.buf.size(), f);
    if (stack.empty()) fflush(f);
}

Root *CKDiagOracle::Find(CKBehavior *beh) {
    auto it = roots.find(beh->GetID());
    if (it != roots.end() && it->second.beh == beh) return &it->second;
    if (it != roots.end()) {   // the CK_ID went to another object without the old one's destructor being seen
        if (it->second.open) {
            // The old root's record is still open: this execution is not traced.
            ++nUntraced;
            std::string out;
            AppendF(out, "untraced\tid=%u\tthe CK_ID belongs to another object while the old root's record is open\n",
                    (unsigned)beh->GetID());
            fwrite(out.data(), 1, out.size(), f);
            return nullptr;
        }
        WriteFinal(it->second, "last");
        roots.erase(it);
    }
    Root &r = roots[beh->GetID()];
    r.num = nextRoot++;
    r.id = beh->GetID();
    r.beh = beh;
    std::string out;
    AppendF(out, "root\t%d\tid=%u\tname=", r.num, (unsigned)r.id);
    AppendName(out, beh->GetName());
    CKBeObject *owner = beh->GetOwner();
    AppendF(out, "\towner=%u\townername=", owner ? (unsigned)owner->GetID() : 0u);
    AppendName(out, owner ? owner->GetName() : nullptr);
    out += '\n';
    fwrite(out.data(), 1, out.size(), f);
    return &r;
}

unsigned CKDiagOracle::Tick() {
    CKTimeManager *tm = ctx->GetTimeManager();
    return tm ? (unsigned)tm->GetMainTickCount() : 0u;
}

static CKDiagOracle *Get(CKContext *ctx) { return (CKDiagOracle *)ctx->m_DiagOracle; }

// ---- hooks (CKBehavior.cpp) ------------------------------------------------------

// The top of CKBehavior::Execute on a behaviour without a parent: opens a
// record. False when the root is not traced (dropped, or already open).
bool CKDiagOracleRootBegin(CKBehavior *beh) {
    CKDiagOracle *o = Get(beh->GetCKContext());
    Root *r = o->Find(beh);
    if (!r || r->dropped) return false;
    if (r->open) {
        // The script runs again inside its own execution (a block calls it):
        // the outer record cannot say which changes are whose.
        // The record carries a `break`; the `drop` follows its `end`.
        for (Open &x : o->stack)
            if (x.root == r) { o->Break(x, "the script ran again inside its own execution"); x.dropRoot = r->num; }
        r->dropped = true;
        ++o->nDrops;
        return false;
    }
    if (CKBehaviorManager *bm = o->ctx->GetBehaviorManager()) {
        // The limit of CKBehavior::RunIteratorStack's loop; a level can change it (CKBehaviorManager::LoadData).
        const int limit = bm->GetBehaviorMaxIteration();
        if (limit != o->maxIteration) {
            o->maxIteration = limit;
            fprintf(o->f, "max_iteration\t%d\n", limit);
        }
    }
    o->stack.emplace_back();
    Open &x = o->stack.back();
    x.root = r;
    x.beh = beh;
    x.seq = ++o->seq;
    r->open = true;
    ++r->execs;
    ++o->nExecs;
    AppendF(x.buf, "exec\t%d\t%lld\tseq=%lld\ttick=%u\tin=", r->num, r->execs, x.seq, o->Tick());
    if (o->stack.size() > 1) {
        const Open &parent = o->stack[o->stack.size() - 2];
        AppendF(x.buf, "%lld/%d", parent.seq, parent.depth > 0 ? parent.calls + 1 : -1);   // the call in progress gets the next number
    } else {
        x.buf += '-';
    }
    // The frame time every block of this execution reads (CKBehaviorManager
    // writes it before its pass; a root the host executes itself sees the
    // last value written), as the bytes of the float.
    x.dt = FloatBits(o->ctx->m_BehaviorContext.DeltaTime);
    x.buf += "\tdt=";
    AppendHex(x.buf, (const unsigned char *)&x.dt, 4);
    x.buf += '\n';
    o->Walk(beh, x.pre);
    o->Structure(beh, x.startStruct);
    o->WriteTypes();
    for (const auto &e : o->entries) x.walk.insert(e.first);
    if (!r->hasStruct || r->force || x.startStruct != r->structure) {
        AppendF(x.buf, "struct\t%s\n", r->hasStruct ? "rewrite" : "first");
        if (r->hasStruct) ++o->nRewrites;
        x.buf += x.startStruct;
        x.buf += "endstruct\n";
        o->WriteMirror(x.buf, "mirror", x.pre);
    } else {
        o->WriteDiff(x.buf, 'x', r->post, x.pre);
    }
    x.recon = x.pre;
    r->structure = x.startStruct;
    r->hasStruct = true;
    r->force = false;
    return true;
}

// The bottom of CKBehavior::Execute, after a RootBegin that returned true.
void CKDiagOracleRootEnd(CKBehavior *beh, int result) {
    CKDiagOracle *o = Get(beh->GetCKContext());
    if (!o) return;
    size_t k = o->stack.size();
    while (k && o->stack[k - 1].beh != beh) --k;
    if (!k) return;
    while (o->stack.size() > k) o->Finish(false, 0);   // records above it that never reached their end
    o->Finish(true, result);
}

// Around the block function call in CKBehavior::ExecuteFunction. True when a
// record is open (the matching CallEnd must then be called).
bool CKDiagOracleCallBegin(CKBehavior *beh) {
    CKDiagOracle *o = Get(beh->GetCKContext());
    if (o->stack.empty()) return false;
    o->callRecords.push_back(o->stack.size());
    Open &x = o->stack.back();
    if (x.depth++ > 0 || x.broken) return true;   // part of an outer call, or nothing more is recorded
    o->Walk(x.beh, x.cur);
    o->CallLines(x, beh);
    return true;
}

void CKDiagOracleCallEnd(CKBehavior *beh, int result) {
    CKDiagOracle *o = Get(beh->GetCKContext());
    if (o->callRecords.empty()) return;
    const size_t n = o->callRecords.back();
    o->callRecords.pop_back();
    while (o->stack.size() > n) o->Finish(false, 0);   // an exception inside the call unwound a nested Execute
    if (o->stack.size() < n) return;
    Open &x = o->stack.back();
    if (--x.depth > 0 || x.broken) return;
    ++x.calls;
    ++o->nCalls;
    int item = -1;
    for (size_t i = 0; i < x.cur.items.size(); ++i)
        if (x.cur.items[i].kind == kFlags && x.cur.items[i].ptr == beh) { item = (int)i; break; }
    AppendF(x.buf, "call\t%d\t%d\tret=%x", x.calls, item, (unsigned)result);
    if (item < 0) AppendF(x.buf, "\tid=%u", (unsigned)beh->GetID());
    x.buf += '\n';
    x.buf += x.callExtra;
    o->nReads += x.extraReads;
    o->nMessages += x.extraMessages;
    o->nCallTimes += x.extraTimes;
    o->Walk(x.beh, x.tmp);
    if (!SameLayout(x.cur, x.tmp)) {
        o->Break(x, "the structure changed in this block call");
        return;
    }
    o->WriteDiff(x.buf, 'c', x.cur, x.tmp, &x.recon);
}

// The top of CKBehavior::~CKBehavior: a traced root that goes away ends with
// the mirror after its last execution. A record of it still open gets a
// `break` and is written after this `final`.
void CKDiagOracleDestroyed(CKBehavior *beh) {
    CKDiagOracle *o = Get(beh->GetCKContext());
    auto it = o->roots.find(beh->GetID());
    if (it == o->roots.end() || it->second.beh != beh) return;
    Root &r = it->second;
    for (Open &x : o->stack)
        if (x.root == &r) { o->Break(x, "the script was destroyed during its execution"); x.root = nullptr; }
    // The number of `final gone` lines: a root with no comparable state (a
    // break since its last clean execution) gets `final <n> none` instead.
    if (!r.dropped && r.hasPost) ++o->nGone;
    o->WriteFinal(r, "gone");
    o->roots.erase(it);
}

// ---- frame records (CKBehaviorManager.cpp, CKContext.cpp, CKBeObject.cpp,
// CKScene.cpp, CKMessageManager.cpp) -------------------------------------------------
// Written to the file when they happen. A record is written when its
// execution ends, so a line written while a record is open comes before that
// record; `in=` names the innermost open record and its block call in
// progress, as an exec line's does.

void CKDiagOracle::In(std::string &out) {
    out += "\tin=";
    if (stack.empty()) { out += '-'; return; }
    const Open &x = stack.back();
    AppendF(out, "%lld/%d", x.seq, x.depth > 0 ? x.calls + 1 : -1);
}

// The object list (CKBehaviorManager::m_BeObjects, in its order, with each
// object's priority) and the script list of each object in it, each when it
// differs from the one last written.
void CKDiagOracle::Lists() {
    CKBehaviorManager *bm = ctx->GetBehaviorManager();
    std::vector<std::pair<CK_ID, int>> objects;
    for (int i = 0; i < bm->GetObjectsCount(); ++i) {
        CKBeObject *b = bm->GetObject(i);
        objects.push_back({b ? b->GetID() : 0, b ? b->GetPriority() : 0});
    }
    std::string out;
    if (objects != objectsWritten) {
        out += "objects\t";
        if (objects.empty()) out += '-';
        for (size_t i = 0; i < objects.size(); ++i) AppendF(out, i ? ",%u:%d" : "%u:%d", (unsigned)objects[i].first, objects[i].second);
        out += '\n';
        objectsWritten = objects;
    }
    for (int i = 0; i < bm->GetObjectsCount(); ++i) {
        CKBeObject *b = bm->GetObject(i);
        if (!b) continue;
        std::vector<CK_ID> scripts;
        for (int k = 0; k < b->GetScriptCount(); ++k) scripts.push_back(b->GetScript(k) ? b->GetScript(k)->GetID() : 0);
        auto it = scriptsWritten.find(b->GetID());
        if (it != scriptsWritten.end() && it->second == scripts) continue;
        AppendF(out, "scripts\t%u\t", (unsigned)b->GetID());
        if (scripts.empty()) out += '-';
        for (size_t k = 0; k < scripts.size(); ++k) AppendF(out, k ? ",%u" : "%u", (unsigned)scripts[k]);
        out += '\n';
        scriptsWritten[b->GetID()] = scripts;
    }
    Write(out);
}

// Points of a frame: 0 CKBehaviorManager::PreProcess (CKContext::Process has
// run the time manager's PreProcess, so the tick is the frame's), 1 the
// behaviour manager's pass after ManageObjectsActivity, 2 the end of the
// pass's execution loop, 3 the end of CKContext::Process (after the
// managers' PostProcess).
void CKDiagOracleFrame(CKContext *ctx, int point) {
    CKDiagOracle *o = Get(ctx);
    std::string out;
    if (point == 0) {
        ++o->nFrames;
        o->phase = "pre";
        o->pass.clear();
        o->table.clear();
        AppendF(out, "frame\t%u\n", o->Tick());
        o->Write(out);
        o->RunPlan();
    } else if (point == 1) {
        const CKDWORD dt = FloatBits(ctx->m_BehaviorContext.DeltaTime);
        out += "pass\tdt=";
        AppendHex(out, (const unsigned char *)&dt, 4);
        out += "\tnext=";
        if (o->table.empty()) out += '-';
        for (size_t i = 0; i < o->table.size(); ++i) AppendF(out, i ? ",%u:%d" : "%u:%d", (unsigned)o->table[i].first, o->table[i].second);
        out += '\n';
        o->Write(out);
        o->table.clear();
        o->Lists();
        o->phase = "pass";
    } else if (point == 2) {
        out += "order\t";
        if (o->pass.empty()) out += '-';
        for (size_t i = 0; i < o->pass.size(); ++i) AppendF(out, i ? ",%u" : "%u", (unsigned)o->pass[i]);
        out += '\n';
        o->Write(out);
        o->pass.clear();
        o->Lists();
        o->phase = "post";
    } else {
        o->Write("endframe\n");
        o->phase = "host";
    }
}

// An entry of the next-frame table (`table`: as ManageObjectsActivity reads
// it, in the table's order), or one call of AddObjectNextFrame (+1) or
// RemoveObjectNextFrame (-1).
void CKDiagOracleNextFrame(CKContext *ctx, CK_ID id, int count, CKBOOL table) {
    CKDiagOracle *o = Get(ctx);
    if (table) { o->table.push_back({id, count}); return; }
    ++o->nObjNext;
    std::string out;
    AppendF(out, "objnext\t%u\t%d", (unsigned)id, count);
    o->In(out);
    out += '\n';
    o->Write(out);
}

// CKBeObject::ExecuteBehaviors, before it executes an active script: the
// activation pass is over.
void CKDiagOracleRun(CKBehavior *script) {
    CKDiagOracle *o = Get(script->GetCKContext());
    o->phase = "loop";
    o->pass.push_back(script->GetID());
}

// A write of the state bits of a behaviour or an IO outside a record, with
// what they were before, which write it was (`write`: activate,
// activate-reset, nextframe, scene, wake, io) and the part of the frame:
// written when the state bits changed, and for every activate-reset (its
// Reset rewrites the graph even when the script's own bits stay), unless the
// object is in the walk of an open record (that record's lines hold the
// change).
void CKDiagOracleFlags(CKObject *obj, CKDWORD before, const char *write) {
    CKDiagOracle *o = Get(obj->GetCKContext());
    const bool beh = obj->GetClassID() == CKCID_BEHAVIOR;
    const CKDWORD mask = beh ? kBehaviorState : kIoState;
    const CKDWORD after = beh ? ((CKBehavior *)obj)->GetFlags() : obj->GetObjectFlags();
    if (!((before ^ after) & mask) && strcmp(write, "activate-reset") != 0) return;
    for (const Open &x : o->stack)
        if (x.walk.count(obj)) return;
    ++o->nFlags;
    std::string out;
    AppendF(out, "flag\t%u\t%08x\t%08x\t%s\t%s", (unsigned)obj->GetID(), (unsigned)(before & mask), (unsigned)(after & mask),
            write, o->phase);
    o->In(out);
    out += '\n';
    o->Write(out);
}

// CKMessageManager::SendMessage. `to` is the recipient's CK_ID, or the class
// of a broadcast (one field in CKMessage).
void CKDiagOracleSend(CKContext *ctx, int type, int sending, CK_ID sender, CKDWORD to) {
    CKDiagOracle *o = Get(ctx);
    ++o->nSends;
    std::string out;
    AppendF(out, "send\t%d\t%s\tsender=%u\tto=%u", type,
            sending == CK_MESSAGE_BROADCAST ? "broadcast" : sending == CK_MESSAGE_GROUP ? "group" : "single", (unsigned)sender, (unsigned)to);
    o->In(out);
    out += '\n';
    o->Write(out);
}

// CKBeObject::AddLastFrameMessage when it adds the message (the message
// manager's PostProcess delivers it).
void CKDiagOracleDeliver(CKBeObject *beo, CKMessage *msg) {
    CKDiagOracle *o = Get(beo->GetCKContext());
    ++o->nDelivers;
    std::string out;
    AppendF(out, "deliver\t%u\t%d\n", (unsigned)beo->GetID(), (int)msg->GetMsgType());
    o->Write(out);
}

// ---- debug plan (BMMO_DIAG_PLAN) --------------------------------------------------

CKObject *CKDiagOracle::Named(const char *name, CK_CLASSID cid) {
    CKObject *obj = ctx->GetObjectByNameAndClass((CKSTRING)name, cid);
    if (!obj) PlanError("tick " + std::to_string(Tick()) + ": no object " + name);
    return obj;
}

// The first sub-behaviour of `graph` named `name` (the mod's Graph::FindFirst).
static CKBehavior *PlanSub(CKBehavior *graph, const char *name) {
    for (int i = 0; i < graph->GetSubBehaviorCount(); ++i) {
        CKBehavior *b = graph->GetSubBehavior(i);
        if (b && b->GetName() && strcmp(b->GetName(), name) == 0) return b;
    }
    PlanError(std::string("no sub-behaviour ") + name + " in " + (graph->GetName() ? graph->GetName() : "-"));
}

// The steps of this frame's tick, run at the top of the frame (CKDiagOracleFrame
// point 0: CKBehaviorManager::PreProcess, before the behaviour manager's pass),
// each as the BML+ mod DebugUtilities does it: score=N writes N into row 0,
// column 0 of the array Energy (the points, which Gameplay_Energy's Timer reads);
// lifeup sends the message Life_Up to the groups All_Gameplay and All_Sound;
// kill activates the behaviour Deactivate Ball in Gameplay_Ingame's BallManager
// and its input 0. lives=N, which the mod does not have, is written like score=N,
// into row 0, column 1 of Energy: the lives, the cell add Life and sub Life in
// Gameplay_Energy change and Deactivate Ball reads before its Test (lives > 0),
// whose False output is Deactivate Ball's Game Over; so lives=0, then kill, ends
// the game. The array writes have no line; the messages have their send lines,
// the activation its two flag lines.
void CKDiagOracle::RunPlan() {
    for (PlanStep &s : plan) {
        if (s.done || s.tick != Tick()) continue;
        s.done = true;
        if (s.action == "score") {
            int v = s.value;
            if (!((CKDataArray *)Named("Energy", CKCID_DATAARRAY))->SetElementValue(0, 0, &v)) PlanError("cannot write Energy row 0 column 0");
        } else if (s.action == "lives") {
            int v = s.value;
            if (!((CKDataArray *)Named("Energy", CKCID_DATAARRAY))->SetElementValue(0, 1, &v)) PlanError("cannot write Energy row 0 column 1");
        } else if (s.action == "lifeup") {
            CKMessageManager *mm = ctx->GetMessageManager();
            const CKMessageType type = mm->AddMessageType((CKSTRING)"Life_Up");
            mm->SendMessageSingle(type, (CKBeObject *)Named("All_Gameplay", CKCID_GROUP));
            mm->SendMessageSingle(type, (CKBeObject *)Named("All_Sound", CKCID_GROUP));
        } else {
            CKBehavior *ingame = (CKBehavior *)Named("Gameplay_Ingame", CKCID_BEHAVIOR);
            CKBehavior *deact = PlanSub(PlanSub(ingame, "BallManager"), "Deactivate Ball");
            CKBehaviorIO *in = deact->GetInput(0);
            if (!in) PlanError("Deactivate Ball has no input");
            deact->Activate(TRUE);   // its own flag line (CKBehavior::Activate)
            const CKDWORD before = in->GetObjectFlags();
            deact->ActivateInput(0, TRUE);
            CKDiagOracleFlags(in, before, "plan");
        }
    }
}

// ---- CKContext -------------------------------------------------------------------

void CKContext::DiagOracleEnable(const char *path) {
    if (m_DiagOracle || !path || !*path) return;
    const int plan = GetBehaviorPlanMode(), native = m_NativeMode;
    if (plan != 0 || native != 0) {
        fprintf(stderr, "oracle trace refused: it needs the plain interpreter (plan mode %d, native mode %d; "
                        "set BMMO_CK_PLAN=0 and BMMO_CK_NATIVE=0)\n", plan, native);
        return;
    }
    std::vector<PlanStep> steps = ParsePlan(getenv("BMMO_DIAG_PLAN"));
    static std::atomic<int> contexts(0);   // a second context in the process writes <path>.<n>
    const int n = contexts++;
    std::string name = path;
    if (n) name += "." + std::to_string(n);
    FILE *f = fopen(name.c_str(), "wb");
    if (!f) { fprintf(stderr, "oracle trace: cannot open %s\n", name.c_str()); return; }
    setvbuf(f, nullptr, _IOFBF, 1 << 20);
    CKDiagOracle *o = new CKDiagOracle;
    o->ctx = this;
    o->f = f;
    o->plan = std::move(steps);
    std::string out = "reck2-oracle-trace\t1\n";
    AppendF(out, "switch\tplan_mode=%d\tnative_mode=%d\n", plan, native);
    const char *envs[] = {"BMMO_CK_PLAN", "BMMO_CK_NATIVE", "BMMO_CK_NATIVE_OPT", "BMMO_WORK_CUTS", "BMMO_REUSE_KEPT", "BMMO_DIAG_SRAND",
                          "BMMO_PARTICLE_LIGHT", "BMMO_DIAG_PLAN"};
    for (const char *e : envs) {
        const char *v = getenv(e);
        AppendF(out, "env\t%s\t", e);
        AppendName(out, v);
        out += '\n';
    }
    out += "sort\toriginal\tXDeterministicQSort\n";
    fwrite(out.data(), 1, out.size(), f);
    m_DiagOracle = o;
}

void CKContext::DiagOracleClose() {
    CKDiagOracle *o = Get(this);
    if (!o) return;
    for (const PlanStep &s : o->plan)
        if (!s.done) fprintf(stderr, "oracle plan: the step at tick %u (%s) never ran\n", s.tick, s.action.c_str());
    std::vector<Root *> order;
    for (auto &it : o->roots) order.push_back(&it.second);
    std::sort(order.begin(), order.end(), [](const Root *a, const Root *b) { return a->num < b->num; });
    for (Root *r : order) {
        if (r->dropped) continue;
        // Changes since the last execution, so that applying every record
        // reaches the closing mirror; not possible when the structure changed.
        CKBehavior *beh = (CKBehavior *)GetObject(r->id);
        if (r->hasPost && beh == r->beh) {
            std::string now;
            o->Structure(beh, now);
            if (now == r->structure) {
                Mirror m;
                o->Walk(beh, m);
                std::string out;
                AppendF(out, "tail\t%d\n", r->num);
                o->WriteDiff(out, 'x', r->post, m);
                fwrite(out.data(), 1, out.size(), o->f);
                r->post = std::move(m);
                o->WriteFinal(*r, "alive");
                continue;
            }
        }
        o->WriteFinal(*r, "last");
    }
    fprintf(o->f, "stats\troots=%d\texecs=%lld\tcalls=%lld\trewrites=%lld\tbreaks=%lld\tedited=%lld\tdrops=%lld\tgone=%lld\tuntraced=%lld\treads=%lld\tmessages=%lld\tcalltimes=%lld"
                  "\tframes=%lld\tflags=%lld\tobjnext=%lld\tsends=%lld\tdelivers=%lld\nendtrace\n",
            o->nextRoot, o->nExecs, o->nCalls, o->nRewrites, o->nBreaks, o->nEdited, o->nDrops, o->nGone, o->nUntraced,
            o->nReads, o->nMessages, o->nCallTimes, o->nFrames, o->nFlags, o->nObjNext, o->nSends, o->nDelivers);
    fclose(o->f);
    delete o;
    m_DiagOracle = nullptr;
}
