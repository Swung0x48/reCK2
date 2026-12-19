# -*- coding: utf-8 -*-
"""N0 census diag for the strip tree (BMMO_DIAG_FRAMEDIFF=<out file>), re-runnable.

Per root script: how many graph-state items one execution changes (and which
"change signature"), what changed between its executions (written from
outside), its time.  Per prototype: calls and inclusive time.  Structural
graph edits: counts, and how many happen while a behaviour runs.
DIAG ONLY - never part of a product build.
"""
import io
import sys

ROOT = "D:/repos/BallanceMMO-strip/"
CK2 = ROOT + "submodule/Ballanced/Source/CK2/"
MARK = "BMMO_DIAG_FRAMEDIFF"


def patch(path, edits):
    with io.open(path, encoding="utf-8", newline="") as f:
        s = f.read()
    crlf = "\r\n" in s
    if crlf:
        s = s.replace("\r\n", "\n")
    before = s
    for old, new in edits:
        added = new.replace(old, "", 1) if old in new else new
        probe = [ln for ln in added.split("\n") if ln.strip()]
        if probe and all(ln in s for ln in probe):
            continue  # already applied
        if s.count(old) != 1:
            sys.exit("%s: anchor count %d for %r" % (path, s.count(old), old[:70]))
        s = s.replace(old, new)
    if s != before:
        if crlf:
            s = s.replace("\n", "\r\n")
        with io.open(path, "w", encoding="utf-8", newline="") as f:
            f.write(s)
        print("patched", path)
    else:
        print("unchanged", path)


def after(sig, line):
    return (sig, sig + "\n" + line)


# ---------------------------------------------------------------- CKContext.h / .cpp
patch(CK2 + "include/CKContext.h", [(
    "    unsigned long long m_DiagRepeatCycles;\n",
    "    unsigned long long m_DiagRepeatCycles;\n"
    "    // DIAG ONLY: BMMO_DIAG_FRAMEDIFF (N0 census, CKBehavior.cpp)\n"
    "    void *m_DiagFrameDiff;\n"
    "    DLL_EXPORT void DiagFrameDiffEnable(const char *path);\n"
    "    DLL_EXPORT void DiagFrameDiffWrite();\n",
)])
patch(CK2 + "src/CKContext.cpp", [(
    "    m_DiagTimedName = nullptr;\n",
    "    m_DiagTimedName = nullptr;\n"
    "    m_DiagFrameDiff = nullptr;   // DIAG ONLY: BMMO_DIAG_FRAMEDIFF\n",
)])

# ---------------------------------------------------------------- CKBehavior.h
patch(CK2 + "include/CKBehavior.h", [(
    "    void DiagHashState(void *hash);                           // DIAG ONLY (BMMO_DIAG_STATE_HASH)\n",
    "    void DiagHashState(void *hash);                           // DIAG ONLY (BMMO_DIAG_STATE_HASH)\n"
    "    void DiagItems(void *items, void *kinds);                 // DIAG ONLY (BMMO_DIAG_FRAMEDIFF): one value per state item\n"
    "    static void DiagEdit(CKContext *ctx, int kind);           // DIAG ONLY (BMMO_DIAG_FRAMEDIFF): a structural edit\n",
)])

# ---------------------------------------------------------------- CKBehavior.cpp
CENSUS = r'''
// ---- DIAG ONLY: BMMO_DIAG_FRAMEDIFF (N0 census) ---------------------------------
#include <string>
#include <unordered_map>
#include <vector>
#include "CKTimeManager.h"
#include "CKBehaviorManager.h"
namespace {
enum { kFdKinds = 8, kFdEdits = 12, kFdSigs = 24, kFdEditTicks = 4000 };
struct FdSig { unsigned long long h; long long n; int changed; };
struct FdRoot {
    std::string name, owner;
    unsigned id = 0;
    std::vector<unsigned long long> post;   // item values after the last execution
    std::vector<unsigned char> kind;
    long long execs = 0, compared = 0, structChanges = 0, foreignExecs = 0, foreignItems = 0, changedTotal = 0, sigOverflow = 0;
    unsigned long long cycles = 0;
    long long hist[6] = {0, 0, 0, 0, 0, 0};   // changed items: 0, 1-4, 5-8, 9-16, 17-32, 33+
    long long kindChanged[kFdKinds] = {0}, kindForeign[kFdKinds] = {0};
    std::vector<FdSig> sigs;
};
struct FdProto { CKGUID guid; std::string name; long long calls = 0; unsigned long long cycles = 0; };
struct FdState {
    std::string path;
    std::unordered_map<unsigned long long, FdRoot> roots;
    std::unordered_map<unsigned long long, FdProto> protos;
    std::vector<unsigned long long> items;
    std::vector<unsigned char> kinds;
    unsigned long long overhead = 0;
    long long edits[kFdEdits] = {0}, editsInBehavior[kFdEdits] = {0};
    std::vector<std::pair<unsigned, long long>> editTicks;   // (main tick, edits in it)
    long long editTicksDropped = 0;
};
FdState *Fd(CKContext *ctx) { return (FdState *)ctx->m_DiagFrameDiff; }
FdRoot &FdRootOf(FdState *fd, CKBehavior *root) {
    DiagHash k;
    k.Mix(root->GetID());
    const char *name = root->GetName() ? root->GetName() : "?";
    k.Bytes(name, strlen(name));
    FdRoot &r = fd->roots[k.h];
    if (r.name.empty()) {
        r.name = name;
        r.id = (unsigned)root->GetID();
        CKBeObject *owner = root->GetOwner();
        r.owner = owner && owner->GetName() ? owner->GetName() : "?";
    }
    return r;
}
void FdBefore(CKBehavior *root) {
    FdState *fd = Fd(root->GetCKContext());
    const unsigned long long t0 = __rdtsc();
    FdRoot &r = FdRootOf(fd, root);
    if (!r.post.empty()) {
        fd->items.clear(); fd->kinds.clear();
        root->DiagItems(&fd->items, &fd->kinds);
        if (fd->items.size() != r.post.size()) { ++r.structChanges; r.post.clear(); }
        else {
            int n = 0;
            for (size_t i = 0; i < r.post.size(); ++i) {
                unsigned long long a = fd->items[i], b = r.post[i];
                if (fd->kinds[i] == 0) { a &= ~(unsigned long long)CKBEHAVIOR_EXECUTEDLASTFRAME; b &= ~(unsigned long long)CKBEHAVIOR_EXECUTEDLASTFRAME; }
                if (a != b) { ++n; ++r.kindForeign[fd->kinds[i]]; }
            }
            if (n) { ++r.foreignExecs; r.foreignItems += n; }
        }
    }
    fd->overhead += __rdtsc() - t0;
}
void FdAfter(CKBehavior *root, unsigned long long spent, unsigned long long overheadAtStart) {
    FdState *fd = Fd(root->GetCKContext());
    const unsigned long long nested = fd->overhead - overheadAtStart;
    const unsigned long long t0 = __rdtsc();
    FdRoot &r = FdRootOf(fd, root);
    ++r.execs;
    r.cycles += spent > nested ? spent - nested : 0;
    fd->items.clear(); fd->kinds.clear();
    root->DiagItems(&fd->items, &fd->kinds);
    if (!r.post.empty() && r.post.size() == fd->items.size()) {
        ++r.compared;
        int n = 0;
        DiagHash sig;
        for (size_t i = 0; i < r.post.size(); ++i)
            if (fd->items[i] != r.post[i]) { ++n; ++r.kindChanged[fd->kinds[i]]; sig.Mix((unsigned)i); }
        ++r.hist[n == 0 ? 0 : n <= 4 ? 1 : n <= 8 ? 2 : n <= 16 ? 3 : n <= 32 ? 4 : 5];
        r.changedTotal += n;
        bool found = false;
        for (FdSig &s : r.sigs) if (s.h == sig.h) { ++s.n; found = true; break; }
        if (!found) { if (r.sigs.size() < kFdSigs) r.sigs.push_back({sig.h, 1, n}); else ++r.sigOverflow; }
    } else if (!r.post.empty()) {
        ++r.structChanges;
    }
    r.post = fd->items;
    if (r.kind.size() != fd->kinds.size()) r.kind = fd->kinds;
    fd->overhead += __rdtsc() - t0;
}
void FdBlock(CKBehavior *beh, unsigned long long spent, unsigned long long overheadAtStart) {
    FdState *fd = Fd(beh->GetCKContext());
    const unsigned long long nested = fd->overhead - overheadAtStart;
    const unsigned long long t0 = __rdtsc();
    const CKGUID g = beh->GetPrototypeGuid();
    FdProto &p = fd->protos[((unsigned long long)g.d1 << 32) | g.d2];
    if (!p.calls) {
        p.guid = g;
        const char *name = beh->GetPrototypeName();
        if (!name || !*name) name = beh->GetName();
        p.name = name ? name : "?";
    }
    ++p.calls;
    p.cycles += spent > nested ? spent - nested : 0;
    fd->overhead += __rdtsc() - t0;
}
}

void CKBehavior::DiagItems(void *itemsPtr, void *kindsPtr) {
    std::vector<unsigned long long> &items = *(std::vector<unsigned long long> *)itemsPtr;
    std::vector<unsigned char> &kinds = *(std::vector<unsigned char> *)kindsPtr;
    // kinds: 0 block flags, 1 input IO, 2 output IO, 3 local parameter, 4 output parameter, 5 link, 6 operation output, 7 graph bookkeeping
    items.push_back(m_Flags); kinds.push_back(0);
    for (int i = 0; i < m_InputArray.Size(); ++i) { CKBehaviorIO *io = (CKBehaviorIO *)m_InputArray[i]; items.push_back(io ? io->m_ObjectFlags : 0); kinds.push_back(1); }
    for (int i = 0; i < m_OutputArray.Size(); ++i) { CKBehaviorIO *io = (CKBehaviorIO *)m_OutputArray[i]; items.push_back(io ? io->m_ObjectFlags : 0); kinds.push_back(2); }
    for (int i = 0; i < GetLocalParameterCount(); ++i) { DiagHash d; DiagHashParam(d, GetLocalParameter(i)); items.push_back(d.h); kinds.push_back(3); }
    for (int i = 0; i < GetOutputParameterCount(); ++i) { DiagHash d; DiagHashParam(d, GetOutputParameter(i)); items.push_back(d.h); kinds.push_back(4); }
    if (!m_GraphData) return;
    BehaviorGraphData *g = m_GraphData;
    for (int i = 0; i < g->m_SubBehaviorLinks.Size(); ++i) {
        CKBehaviorLink *l = (CKBehaviorLink *)g->m_SubBehaviorLinks[i];
        DiagHash d;
        if (l) { d.Mix(l->GetActivationDelay()); d.Mix(l->GetInitialActivationDelay()); d.Mix(l->GetOldFlags()); }
        items.push_back(d.h); kinds.push_back(5);
    }
    {
        DiagHash d;
        d.Mix(g->m_Links.Size());
        for (int i = 0; i < g->m_Links.Size(); ++i) d.Mix(g->m_Links[i] ? g->m_Links[i]->GetID() : 0);
        d.Mix(g->m_BehaviorIteratorIndex);
        items.push_back(d.h); kinds.push_back(7);
    }
    for (int i = 0; i < g->m_Operations.Size(); ++i) {
        CKParameterOperation *op = (CKParameterOperation *)g->m_Operations[i];
        DiagHash d;
        if (op) DiagHashParam(d, op->GetOutParameter());
        items.push_back(d.h); kinds.push_back(6);
    }
    for (int i = 0; i < g->m_SubBehaviors.Size(); ++i) {
        CKBehavior *sub = (CKBehavior *)g->m_SubBehaviors[i];
        if (sub && sub != this) sub->DiagItems(itemsPtr, kindsPtr);
    }
}

void CKBehavior::DiagEdit(CKContext *ctx, int kind) {
    FdState *fd = ctx ? Fd(ctx) : nullptr;
    if (!fd || kind < 0 || kind >= kFdEdits) return;
    ++fd->edits[kind];
    CKBehaviorManager *bm = ctx->GetBehaviorManager();
    if (bm && bm->m_CurrentBehavior) ++fd->editsInBehavior[kind];
    CKTimeManager *tm = ctx->GetTimeManager();
    const unsigned tick = tm ? (unsigned)tm->GetMainTickCount() : 0;
    if (!fd->editTicks.empty() && fd->editTicks.back().first == tick) ++fd->editTicks.back().second;
    else if (fd->editTicks.size() < kFdEditTicks) fd->editTicks.push_back({tick, 1});
    else ++fd->editTicksDropped;
}

void CKContext::DiagFrameDiffEnable(const char *path) {
    if (m_DiagFrameDiff || !path || !*path) return;
    FdState *fd = new FdState;
    fd->path = path;
    m_DiagFrameDiff = fd;
}

void CKContext::DiagFrameDiffWrite() {
    FdState *fd = Fd(this);
    if (!fd) return;
    FILE *f = fopen(fd->path.c_str(), "w");
    if (!f) return;
    for (const auto &it : fd->roots) {
        const FdRoot &r = it.second;
        long long count[kFdKinds] = {0};
        for (unsigned char k : r.kind) if (k < kFdKinds) ++count[k];
        fprintf(f, "root\t%u\t%s\t%s\texecs=%lld\tcompared=%lld\tcycles=%llu\titems=%zu\tstruct=%lld\tforeign_execs=%lld\tforeign_items=%lld\tchanged=%lld",
                r.id, r.name.c_str(), r.owner.c_str(), r.execs, r.compared, r.cycles, r.kind.size(), r.structChanges, r.foreignExecs, r.foreignItems, r.changedTotal);
        fprintf(f, "\thist=%lld,%lld,%lld,%lld,%lld,%lld", r.hist[0], r.hist[1], r.hist[2], r.hist[3], r.hist[4], r.hist[5]);
        fprintf(f, "\tkcount="); for (int k = 0; k < kFdKinds; ++k) fprintf(f, "%s%lld", k ? "," : "", count[k]);
        fprintf(f, "\tkchanged="); for (int k = 0; k < kFdKinds; ++k) fprintf(f, "%s%lld", k ? "," : "", r.kindChanged[k]);
        fprintf(f, "\tkforeign="); for (int k = 0; k < kFdKinds; ++k) fprintf(f, "%s%lld", k ? "," : "", r.kindForeign[k]);
        fprintf(f, "\tnsigs=%zu\toverflow=%lld\tsigs=", r.sigs.size(), r.sigOverflow);
        for (size_t i = 0; i < r.sigs.size(); ++i) fprintf(f, "%s%016llx:%lld:%d", i ? ";" : "", r.sigs[i].h, r.sigs[i].n, r.sigs[i].changed);
        fprintf(f, "\n");
    }
    for (const auto &it : fd->protos) {
        const FdProto &p = it.second;
        fprintf(f, "proto\t%08x,%08x\t%s\tcalls=%lld\tcycles=%llu\n", (unsigned)p.guid.d1, (unsigned)p.guid.d2, p.name.c_str(), p.calls, p.cycles);
    }
    for (int k = 0; k < kFdEdits; ++k) fprintf(f, "edits\t%d\ttotal=%lld\tin_behavior=%lld\n", k, fd->edits[k], fd->editsInBehavior[k]);
    for (const auto &t : fd->editTicks) fprintf(f, "edit_tick\t%u\t%lld\n", t.first, t.second);
    fprintf(f, "edit_ticks_dropped\t%lld\noverhead_cycles\t%llu\n", fd->editTicksDropped, fd->overhead);
    fclose(f);
}
// ---- end of BMMO_DIAG_FRAMEDIFF ---------------------------------------------------
'''

edits = [
    ("\n#if defined(_MSC_VER)\n#include <excpt.h>\n#endif\n",
     CENSUS + "\n#if defined(_MSC_VER)\n#include <excpt.h>\n#endif\n"),
    ("    if ((m_Flags & CKBEHAVIOR_USEFUNCTION) != 0) {\n        retVal = ExecuteFunction();\n    } else {\n",
     "    if ((m_Flags & CKBEHAVIOR_USEFUNCTION) != 0) {\n"
     "        if (m_Context->m_DiagFrameDiff) {   // DIAG ONLY (BMMO_DIAG_FRAMEDIFF): calls and time per prototype\n"
     "            const unsigned long long fdO = Fd(m_Context)->overhead, fdT = __rdtsc();\n"
     "            retVal = ExecuteFunction();\n"
     "            FdBlock(this, __rdtsc() - fdT, fdO);\n"
     "        } else\n"
     "            retVal = ExecuteFunction();\n"
     "    } else {\n"
     "        const bool fdRoot = m_Context->m_DiagFrameDiff && !m_BehParent;   // DIAG ONLY (BMMO_DIAG_FRAMEDIFF)\n"
     "        unsigned long long fdO = 0, fdT = 0;\n"
     "        if (fdRoot) { FdBefore(this); fdO = Fd(m_Context)->overhead; fdT = __rdtsc(); }\n"),
    ("        if (diagTimed) {\n            const unsigned long long diagSpent = __rdtsc() - diagT0;\n",
     "        if (fdRoot) FdAfter(this, __rdtsc() - fdT, fdO);   // DIAG ONLY (BMMO_DIAG_FRAMEDIFF)\n"
     "        if (diagTimed) {\n            const unsigned long long diagSpent = __rdtsc() - diagT0;\n"),
]
HOOKS = [
    ("CKERROR CKBehavior::AddSubBehavior(CKBehavior *cbk) {", 0),
    ("CKBehavior *CKBehavior::RemoveSubBehavior(int pos) {", 1),
    ("CKERROR CKBehavior::AddSubBehaviorLink(CKBehaviorLink *cbkl) {", 2),
    ("CKBehaviorLink *CKBehavior::RemoveSubBehaviorLink(CKBehaviorLink *cbkl) {", 3),
    ("CKBehaviorLink *CKBehavior::RemoveSubBehaviorLink(int pos) {", 3),
    ("CKBehaviorIO *CKBehavior::CreateOutput(CKSTRING name) {", 4),
    ("CKBehaviorIO *CKBehavior::CreateInput(CKSTRING name) {", 4),
    ("CKERROR CKBehavior::DeleteOutput(int pos) {", 5),
    ("CKERROR CKBehavior::DeleteInput(int pos) {", 5),
    ("void CKBehavior::AddInputParameter(CKParameterIn *in) {", 6),
    ("void CKBehavior::AddOutputParameter(CKParameterOut *out) {", 6),
    ("void CKBehavior::AddLocalParameter(CKParameterLocal *loc) {", 6),
    ("CKParameterIn *CKBehavior::RemoveInputParameter(int pos) {", 7),
    ("CKParameterOut *CKBehavior::RemoveOutputParameter(int pos) {", 7),
    ("CKParameterLocal *CKBehavior::RemoveLocalParameter(int pos) {", 7),
    ("void CKBehavior::UseGraph() {", 11),
    ("void CKBehavior::UseFunction() {", 11),
    ("void CKBehavior::SetFunction(CKBEHAVIORFCT fct) {", 11),
]
for sig, kind in HOOKS:
    line = "    DiagEdit(m_Context, %d);   // DIAG ONLY (BMMO_DIAG_FRAMEDIFF) %s" % (kind, sig.split("::")[1].split("(")[0] + ("" if "(int pos)" not in sig else " by position"))
    edits.append(after(sig, line))
patch(CK2 + "src/CKBehavior.cpp", edits)

patch(CK2 + "src/CKParameterIn.cpp", [
    after("CKERROR CKParameterIn::SetDirectSource(CKParameter *param) {", "    CKBehavior::DiagEdit(m_Context, 8);   // DIAG ONLY (BMMO_DIAG_FRAMEDIFF) SetDirectSource"),
    after("CKERROR CKParameterIn::ShareSourceWith(CKParameterIn *param) {", "    CKBehavior::DiagEdit(m_Context, 8);   // DIAG ONLY (BMMO_DIAG_FRAMEDIFF) ShareSourceWith"),
])
patch(CK2 + "src/CKParameterOut.cpp", [
    after("CKERROR CKParameterOut::AddDestination(CKParameter *param, CKBOOL CheckType) {", "    CKBehavior::DiagEdit(m_Context, 9);   // DIAG ONLY (BMMO_DIAG_FRAMEDIFF) AddDestination"),
    after("void CKParameterOut::RemoveDestination(CKParameter *param) {", "    CKBehavior::DiagEdit(m_Context, 9);   // DIAG ONLY (BMMO_DIAG_FRAMEDIFF) RemoveDestination"),
])
patch(CK2 + "src/CKBehaviorLink.cpp", [
    after("CKERROR CKBehaviorLink::SetInBehaviorIO(CKBehaviorIO *ckbioin) {", "    CKBehavior::DiagEdit(m_Context, 10);   // DIAG ONLY (BMMO_DIAG_FRAMEDIFF) SetInBehaviorIO"),
    after("CKERROR CKBehaviorLink::SetOutBehaviorIO(CKBehaviorIO *ckbioout) {", "    CKBehavior::DiagEdit(m_Context, 10);   // DIAG ONLY (BMMO_DIAG_FRAMEDIFF) SetOutBehaviorIO"),
])

# ---------------------------------------------------------------- headless engine
patch(ROOT + "BallanceMMOServer/sim/headless_engine.cpp", [
    ("            context->m_DiagRepeat = std::getenv(\"BMMO_DIAG_NATIVE_REPEAT\") ? 1 : 0;   // DIAG ONLY\n",
     "            context->m_DiagRepeat = std::getenv(\"BMMO_DIAG_NATIVE_REPEAT\") ? 1 : 0;   // DIAG ONLY\n"
     "            if (const char* fdp = std::getenv(\"BMMO_DIAG_FRAMEDIFF\")) context->DiagFrameDiffEnable(fdp);   // DIAG ONLY (N0 census)\n"),
    ("        if (context_ && context_->m_DiagTimedCompactCalls)   // DIAG ONLY\n",
     "        if (context_) context_->DiagFrameDiffWrite();   // DIAG ONLY (BMMO_DIAG_FRAMEDIFF)\n"
     "        if (context_ && context_->m_DiagTimedCompactCalls)   // DIAG ONLY\n"),
])
print("done")
