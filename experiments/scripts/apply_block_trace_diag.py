"""DIAG ONLY (never product): env BMMO_DIAG_BLOCK_TRACE=FILE writes one line per frame: main tick count, number of
building-block calls, FNV-1a hash of (behaviour id, active input mask) of every call in order.
python apply_block_trace_diag.py WORKTREE"""
import pathlib, sys

p = pathlib.Path(sys.argv[1]) / 'submodule/Ballanced/Source/CK2/src/CKBehavior.cpp'
raw = p.read_bytes().decode('utf-8')
crlf = '\r\n' in raw
t = raw.replace('\r\n', '\n')
if 'BMMO_DIAG_BLOCK_TRACE' in t:
    sys.exit('already patched')
old = 'int CKBehavior::ExecuteFunction() {\n'
assert t.count(old) == 1
t = t.replace(old, '''#include "CKTimeManager.h"
#include <cstdlib>
static void BmmoDiagBlockTrace(CKBehavior *beh, CKContext *ctx) {
    static FILE *trace = nullptr;
    static bool opened = false;
    static unsigned lastTick = 0xffffffffu, count = 0;
    static unsigned long long hash = 0;
    if (!opened) {
        opened = true;
        if (const char *p = std::getenv("BMMO_DIAG_BLOCK_TRACE")) trace = fopen(p, "w");
    }
    if (!trace) return;
    const unsigned tick = (unsigned)ctx->GetTimeManager()->GetMainTickCount();
    if (tick != lastTick) {
        if (count) fprintf(trace, "%u %u %016llx\\n", lastTick, count, hash);
        lastTick = tick; count = 0; hash = 1469598103934665603ull;
    }
    unsigned ins = 0;
    for (int i = 0; i < beh->GetInputCount() && i < 32; ++i)
        if (beh->IsInputActive(i)) ins |= 1u << i;
    hash = (hash ^ (unsigned long long)beh->GetID()) * 1099511628211ull;
    hash = (hash ^ (unsigned long long)ins) * 1099511628211ull;
    ++count;
}

int CKBehavior::ExecuteFunction() {
    BmmoDiagBlockTrace(this, m_Context);
''')
if crlf:
    t = t.replace('\n', '\r\n')
p.write_bytes(t.encode('utf-8'))
print('patched', p)
