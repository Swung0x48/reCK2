"""DIAG ONLY (remove before landing): env BMMO_DIAG_STATE_HASH=FILE (with BMMO_DIAG_TIME_ROOT=NAME) writes, after every
Execute of that root script, one line: call number, FNV-1a hash of the whole graph's state (every behaviour's flags,
IO flags, link delays and flags, delayed-link lists and stack index, the bytes of every local, output and operation
output parameter except pointer-like types), and of the Energy and LifeBalls arrays.
On top of apply_native_timer_diag.py.  python apply_native_hash_diag.py WORKTREE"""
import pathlib, sys

W = pathlib.Path(sys.argv[1])
CK = W / 'submodule/Ballanced/Source/CK2'
p = CK / 'src/CKBehavior.cpp'
raw = p.read_bytes().decode('utf-8')
t = raw.replace('\r\n', '\n')
assert 'BMMO_DIAG_STATE_HASH' not in t

old_inc = '#include "CKBehaviorPlan.h"\n#include <intrin.h>\n'
assert t.count(old_inc) == 1
t = t.replace(old_inc, old_inc + '''#include "CKDataArray.h"
#include "CKParameterOperation.h"
#include <cstdlib>
namespace {
struct DiagHash {
    unsigned long long h = 1469598103934665603ull;
    void Bytes(const void *p, size_t n) {
        const unsigned char *b = (const unsigned char *)p;
        for (size_t i = 0; i < n; ++i) h = (h ^ b[i]) * 1099511628211ull;
    }
    template <class T> void Mix(T v) { Bytes(&v, sizeof(v)); }
};
void DiagHashParam(DiagHash &d, CKParameter *p) {
    if (!p) { d.Mix(0); return; }
    const CKGUID g = p->GetGUID();
    d.Mix(g.d1); d.Mix(g.d2);
    if (g == CKPGUID_POINTER || g == CKPGUID_VOIDBUF || g == CKPGUID_OBJECTARRAY || g == CKPGUID_2DCURVE ||
        g == CKPGUID_COPYDEPENDENCIES || g == CKPGUID_DELETEDEPENDENCIES || g == CKPGUID_REPLACEDEPENDENCIES ||
        g == CKPGUID_SAVEDEPENDENCIES) return;   // pointers
    const int size = p->GetDataSize();
    void *data = p->GetReadDataPtr(FALSE);
    d.Mix(size);
    if (data && size > 0) d.Bytes(data, (size_t)size);
}
void DiagHashArray(DiagHash &d, CKContext *ctx, const char *name) {
    CKDataArray *a = (CKDataArray *)ctx->GetObjectByNameAndClass((CKSTRING)name, CKCID_DATAARRAY);
    if (!a) { d.Mix(-1); return; }
    const int rows = a->GetRowCount(), cols = a->GetColumnCount();
    d.Mix(rows); d.Mix(cols);
    for (int r = 0; r < rows; ++r)
        for (int c = 0; c < cols; ++c) {
            CKUINTPTR *e = a->GetElement(r, c);
            if (!e) { d.Mix(-2); continue; }
            switch (a->GetColumnType(c)) {
            case CKARRAYTYPE_INT: case CKARRAYTYPE_FLOAT: case CKARRAYTYPE_OBJECT: d.Mix((CKDWORD)*e); break;
            case CKARRAYTYPE_STRING: { const char *s = (const char *)*e; if (s) d.Bytes(s, strlen(s)); d.Mix(0); } break;
            default: d.Mix(-3); break;
            }
        }
}
}

void CKBehavior::DiagHashState(void *hashPtr) {
    DiagHash &d = *(DiagHash *)hashPtr;
    d.Mix(GetID()); d.Mix(m_Flags);
    for (int i = 0; i < m_InputArray.Size(); ++i) { CKBehaviorIO *io = (CKBehaviorIO *)m_InputArray[i]; d.Mix(io ? io->m_ObjectFlags : 0); }
    for (int i = 0; i < m_OutputArray.Size(); ++i) { CKBehaviorIO *io = (CKBehaviorIO *)m_OutputArray[i]; d.Mix(io ? io->m_ObjectFlags : 0); }
    for (int i = 0; i < GetLocalParameterCount(); ++i) DiagHashParam(d, GetLocalParameter(i));
    for (int i = 0; i < GetOutputParameterCount(); ++i) DiagHashParam(d, GetOutputParameter(i));
    if (!m_GraphData) return;
    BehaviorGraphData *g = m_GraphData;
    for (int i = 0; i < g->m_SubBehaviorLinks.Size(); ++i) {
        CKBehaviorLink *l = (CKBehaviorLink *)g->m_SubBehaviorLinks[i];
        if (!l) { d.Mix(0); continue; }
        d.Mix(l->GetID()); d.Mix(l->GetActivationDelay()); d.Mix(l->GetInitialActivationDelay()); d.Mix(l->GetOldFlags());
    }
    d.Mix(g->m_Links.Size());
    for (int i = 0; i < g->m_Links.Size(); ++i) d.Mix(g->m_Links[i] ? g->m_Links[i]->GetID() : 0);
    d.Mix(g->m_BehaviorIteratorIndex);
    for (int i = 0; i < g->m_Operations.Size(); ++i) {
        CKParameterOperation *op = (CKParameterOperation *)g->m_Operations[i];
        if (op) DiagHashParam(d, op->GetOutParameter());
    }
    for (int i = 0; i < g->m_SubBehaviors.Size(); ++i) {
        CKBehavior *sub = (CKBehavior *)g->m_SubBehaviors[i];
        if (sub && sub != this) sub->DiagHashState(hashPtr);
    }
}

static void DiagWriteStateHash(CKBehavior *root, CKContext *ctx, long long call) {
    static FILE *out = nullptr;
    static bool opened = false;
    if (!opened) {
        opened = true;
        if (const char *f = std::getenv("BMMO_DIAG_STATE_HASH")) out = fopen(f, "w");
    }
    if (!out) return;
    DiagHash d;
    root->DiagHashState(&d);
    DiagHashArray(d, ctx, "Energy");
    DiagHashArray(d, ctx, "LifeBalls");
    fprintf(out, "%lld %016llx\\n", call, d.h);
}
''')
old = '''            ++m_Context->m_DiagTimedCalls;
        }
'''
assert t.count(old) == 1
t = t.replace(old, '''            ++m_Context->m_DiagTimedCalls;
            DiagWriteStateHash(this, m_Context, m_Context->m_DiagTimedCalls);
        }
''')
p.write_bytes(t.replace('\n', '\r\n').encode('utf-8'))

h = CK / 'include/CKBehavior.h'
hr = h.read_bytes().decode('utf-8').replace('\r\n', '\n')
a = '    BehaviorLinkPlan *NativePlan();                           // the graph\'s plan if it is usable (no fallback)\n'
assert hr.count(a) == 1
hr = hr.replace(a, a + '    void DiagHashState(void *hash);                           // DIAG ONLY (BMMO_DIAG_STATE_HASH)\n')
h.write_bytes(hr.replace('\n', '\r\n').encode('utf-8'))
print('patched')
