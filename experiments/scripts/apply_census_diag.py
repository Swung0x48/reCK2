"""DIAG ONLY (never product): env BMMO_DIAG_CENSUS=ROOTNAME counts, for every behaviour inside root scripts with
that name, how many times CKBehavior::Execute ran and its inclusive TSC cycles; prints the table at exit to the
file in BMMO_DIAG_CENSUS_OUT (default stderr).  python apply_census_diag.py WORKTREE  (--revert restores)"""
import pathlib, sys

p = pathlib.Path(sys.argv[1]) / 'submodule/Ballanced/Source/CK2/src/CKBehavior.cpp'
bak = p.with_suffix('.cpp.census_bak')
if len(sys.argv) > 2 and sys.argv[2] == '--revert':
    p.write_bytes(bak.read_bytes()); bak.unlink()
    h = pathlib.Path(sys.argv[1]) / 'submodule/Ballanced/Source/CK2/include/CKBehavior.h'
    hb = h.with_suffix('.h.census_bak'); h.write_bytes(hb.read_bytes()); hb.unlink(); print('reverted'); sys.exit()
raw = p.read_bytes()
t = raw.decode('utf-8')
if 'BMMO_DIAG_CENSUS' in t:
    sys.exit('already patched')
bak.write_bytes(raw)
crlf = '\r\n' in t
t = t.replace('\r\n', '\n')
old = 'int CKBehavior::Execute(float delta) {\n    int retVal = 0;\n'
assert t.count(old) == 1
t = t.replace(old, '''#include <intrin.h>
#include <cstdlib>
#include <map>
#include <string>
#include <algorithm>
#include <vector>
namespace {
struct BmmoCensusRow { unsigned long long calls = 0, cycles = 0; std::string path, proto; int depth = 0; };
struct BmmoCensus {
    int state = 0; std::string root; std::map<CKBehavior *, BmmoCensusRow> rows;
    unsigned long long rootFrames = 0;
    ~BmmoCensus() {
        if (state != 1) return;
        FILE *f = stderr;
        if (const char *o = std::getenv("BMMO_DIAG_CENSUS_OUT")) if (FILE *g = fopen(o, "w")) f = g;
        std::vector<BmmoCensusRow *> v;
        for (auto &kv: rows) v.push_back(&kv.second);
        std::sort(v.begin(), v.end(), [](auto *a, auto *b) { return a->path < b->path; });
        fprintf(f, "census root=%s rootcalls=%llu\\n", root.c_str(), rootFrames);
        for (auto *r: v)
            fprintf(f, "%10llu %14llu %8.1f  %s{%s}\\n", r->calls, r->cycles,
                    r->calls ? double(r->cycles) / r->calls : 0.0, r->path.c_str(), r->proto.c_str());
        if (f != stderr) fclose(f);
    }
};
BmmoCensus g_bmmoCensus;
CKBehavior *BmmoCensusRoot(CKBehavior *b) { while (b->GetParent()) b = b->GetParent(); return b; }
}

int CKBehavior::Execute(float delta) {
    if (g_bmmoCensus.state == 0) {
        const char *e = std::getenv("BMMO_DIAG_CENSUS");
        g_bmmoCensus.state = e ? 1 : 2; if (e) g_bmmoCensus.root = e;
    }
    if (g_bmmoCensus.state == 1) {
        CKBehavior *root = BmmoCensusRoot(this);
        if (root->GetName() && g_bmmoCensus.root == root->GetName()) {
            BmmoCensusRow &row = g_bmmoCensus.rows[this];
            if (!row.calls) {
                std::string path;
                for (CKBehavior *b = this; b; b = b->GetParent()) {
                    path = std::string(b->GetName() ? b->GetName() : "?") + "#" + std::to_string(b->GetID()) + (path.empty() ? "" : "/") + path;
                    ++row.depth;
                }
                row.path = path;
                row.proto = GetPrototypeName() ? GetPrototypeName() : (IsUsingFunction() ? "?" : "graph");
            }
            if (root == this) ++g_bmmoCensus.rootFrames;
            ++row.calls;
            const unsigned long long t0 = __rdtsc();
            const int r = ExecuteBmmoCensused(delta);
            row.cycles += __rdtsc() - t0;
            return r;
        }
    }
    return ExecuteBmmoCensused(delta);
}

int CKBehavior::ExecuteBmmoCensused(float delta) {
    int retVal = 0;
''')
h = pathlib.Path(sys.argv[1]) / 'submodule/Ballanced/Source/CK2/include/CKBehavior.h'
hb = h.read_bytes(); ht = hb.decode('utf-8')
anchor = 'DLL_EXPORT int Execute(float delta);'
assert ht.count(anchor) == 1, ht.count(anchor)
h.with_suffix('.h.census_bak').write_bytes(hb)
ht = ht.replace(anchor, anchor + ' int ExecuteBmmoCensused(float delta);')
h.write_bytes(ht.encode('utf-8'))
if crlf:
    t = t.replace('\n', '\r\n')
p.write_bytes(t.encode('utf-8'))
print('patched', p, h)
