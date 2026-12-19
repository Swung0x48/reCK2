"""DIAG ONLY (remove before landing): env BMMO_DIAG_TIME_ROOT=NAME times every Execute of the root script NAME
(TSC cycles, graph branch only) and prints 'diag root: NAME calls= cycles= per_call=' at the engine's end.
On top of apply_native_n1.py.  python apply_native_timer_diag.py WORKTREE"""
import pathlib, sys

W = pathlib.Path(sys.argv[1])
CK = W / 'submodule/Ballanced/Source/CK2'


def edit(path, pairs):
    raw = path.read_bytes().decode('utf-8')
    crlf = '\r\n' in raw
    t = raw.replace('\r\n', '\n')
    for old, new, count in pairs:
        n = t.count(old)
        assert n == count, (path.name, old[:60], n)
        t = t.replace(old, new)
    if crlf:
        t = t.replace('\n', '\r\n')
    path.write_bytes(t.encode('utf-8'))


edit(CK / 'include/CKContext.h', [
    ('    int m_NativeDeopts;    // ... handed to the interpreter in the middle\n',
     '    int m_NativeDeopts;    // ... handed to the interpreter in the middle\n'
     '    // DIAG ONLY: BMMO_DIAG_TIME_ROOT\n'
     '    const char *m_DiagTimedName;\n    CKBehavior *m_DiagTimedRoot;\n'
     '    unsigned long long m_DiagTimedCycles;\n    long long m_DiagTimedCalls;\n', 1),
])
edit(CK / 'src/CKContext.cpp', [
    ('    m_NativeDeopts = 0;\n',
     '    m_NativeDeopts = 0;\n    m_DiagTimedName = nullptr;\n    m_DiagTimedRoot = nullptr;\n'
     '    m_DiagTimedCycles = 0;\n    m_DiagTimedCalls = 0;\n', 1),
])
edit(CK / 'src/CKBehavior.cpp', [
    ('#include "CKBehaviorPlan.h"\n', '#include "CKBehaviorPlan.h"\n#include <intrin.h>\n', 1),
    ('''        if (!(m_Context->m_NativeMode && NativeRun(delta))) {
            CheckIOsActivation();
            retVal = RunIteratorStack(delta, 0);
            CheckBehaviorActivity();
        }
''', '''        // DIAG ONLY (BMMO_DIAG_TIME_ROOT)
        if (m_Context->m_DiagTimedName && !m_Context->m_DiagTimedRoot && !GetParent() && GetName() &&
            strcmp(GetName(), m_Context->m_DiagTimedName) == 0)
            m_Context->m_DiagTimedRoot = this;
        const bool diagTimed = m_Context->m_DiagTimedRoot == this;
        const unsigned long long diagT0 = diagTimed ? __rdtsc() : 0;
        if (!(m_Context->m_NativeMode && NativeRun(delta))) {
            CheckIOsActivation();
            retVal = RunIteratorStack(delta, 0);
            CheckBehaviorActivity();
        }
        if (diagTimed) {
            m_Context->m_DiagTimedCycles += __rdtsc() - diagT0;
            ++m_Context->m_DiagTimedCalls;
        }
''', 1),
])
edit(W / 'BallanceMMOServer/sim/headless_engine.cpp', [
    ('            context->m_NativeMode = native && *native ? std::atoi(native) : 0;\n',
     '            context->m_NativeMode = native && *native ? std::atoi(native) : 0;\n'
     '            context->m_DiagTimedName = std::getenv("BMMO_DIAG_TIME_ROOT");   // DIAG ONLY\n', 1),
    ('        if (context_) {\n            context_->Reset();',
     '        if (context_ && context_->m_DiagTimedName)   // DIAG ONLY\n'
     '            std::fprintf(stderr, "diag root: %s calls=%lld cycles=%llu per_call=%.1f\\n", context_->m_DiagTimedName,\n'
     '                         context_->m_DiagTimedCalls, context_->m_DiagTimedCycles,\n'
     '                         context_->m_DiagTimedCalls ? double(context_->m_DiagTimedCycles) / double(context_->m_DiagTimedCalls) : 0.0);\n'
     '        if (context_) {\n            context_->Reset();', 1),
])
print('patched')
