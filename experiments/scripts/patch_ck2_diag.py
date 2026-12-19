"""Diag only: Ballanced CK2 sums its own always-on per-frame timers at the end of every CKContext::Process -
ProcessTime, TotalBehaviorExecution, each manager's m_ProcessingTime (Pre + Post), and the frame's counters.
bmmo_diag_ck_reset() / bmmo_diag_ck_print() bound the window (the run loop of SimTool --tas or of the studio host).

  python patch_ck2_diag.py SRC_ROOT   (SRC_ROOT = OUT/src of build_engine.py)
"""
import sys, pathlib

root = pathlib.Path(sys.argv[1])
ck = root / 'submodule/Ballanced/Source/CK2/src/CKContext.cpp'
s = ck.read_text(encoding='utf-8')
if 'bmmo_diag_ck_print' not in s:
    anchor = 'CKERROR CKContext::Process() {\n'
    assert s.count(anchor) == 1
    s = s.replace(anchor, '''#include <map>
#include <string>
#include <cstdio>
namespace {
    struct bmmo_diag_ck {
        double process = 0, behavior = 0;
        long long frames = 0, behaviors = 0, blocks = 0, links = 0;
        std::map<std::string, double> managers;
    };
    bmmo_diag_ck &bmmo_diag() { static bmmo_diag_ck d; return d; }
}
void bmmo_diag_ck_reset() { bmmo_diag() = bmmo_diag_ck(); }
void bmmo_diag_ck_print() {
    const bmmo_diag_ck &d = bmmo_diag();
    double mgr = 0;
    for (const auto &kv: d.managers) mgr += kv.second;
    std::fprintf(stderr, "ckdiag: frames=%lld process_ms=%.3f behavior_ms=%.3f managers_ms=%.3f unaccounted_in_process_ms=%.3f "
                 "behaviors=%lld blocks=%lld links=%lld\\n", d.frames, d.process, d.behavior, mgr, d.process - d.behavior - mgr,
                 d.behaviors, d.blocks, d.links);
    for (const auto &kv: d.managers)
        if (kv.second > 0.0005) std::fprintf(stderr, "ckdiag-manager: %10.3f ms  %s\\n", kv.second, kv.first.c_str());
}
''' + anchor)
    a = '        m_Stats.ProcessTime = profiler.Current();\n'
    assert s.count(a) == 1
    s = s.replace(a, a + '''        {
            bmmo_diag_ck &d = bmmo_diag();
            ++d.frames;
            d.process += m_Stats.ProcessTime;
            d.behavior += m_Stats.TotalBehaviorExecution;
            d.behaviors += m_Stats.BehaviorsExecuted;
            d.blocks += m_Stats.BuildingBlockExecuted;
            d.links += m_Stats.BehaviorLinksParsed;
            for (int i = 0; i < GetManagerCount(); ++i) {
                CKBaseManager *m = GetManager(i);
                if (m && m->m_ProcessingTime > 0.0f) d.managers[m->GetName() ? m->GetName() : "?"] += m->m_ProcessingTime;
            }
        }
''')
    ck.write_text(s, encoding='utf-8', newline='\n')
    print('CK2 patched')

sim = root / 'BallanceMMOServer/sim/sim_tool.cpp'
s = sim.read_text(encoding='utf-8')
if 'bmmo_diag_ck_reset' not in s:
    loop = '        for (size_t f = 0; f < frames.size() && !finished; ++f) {\n            if (static_cast<int>(f) == args.tas_reset_frame && physics) {\n'
    if s.count(loop) == 1:
        s = s.replace(loop, '        bmmo_diag_ck_reset();\n' + loop)
        end = '        const double secs = std::chrono::duration<double>(std::chrono::steady_clock::now() - started).count();\n'
        assert s.count(end) == 1
        s = s.replace(end, end + '        bmmo_diag_ck_print();\n')
        s = 'void bmmo_diag_ck_reset();\nvoid bmmo_diag_ck_print();\n' + s
        sim.write_text(s, encoding='utf-8', newline='\n')
        print('SimTool patched')

host = root / 'BallanceMMOServer/sim/studio_host.cpp'
if host.exists():
    s = host.read_text(encoding='utf-8')
    if 'bmmo_diag_ck_reset' not in s:
        a = '    const uint32_t flags = BTS_RUN_STOP_AT_FINISH | (a.stop_at_gameover ? BTS_RUN_STOP_AT_GAMEOVER : 0u);\n    const auto t0 = std::chrono::steady_clock::now();\n'
        assert s.count(a) == 1
        s = s.replace(a, a + '    bmmo_diag_ck_reset();\n')
        b = '    double secs = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();\n    if (text) std::fclose(text);\n'
        assert s.count(b) == 1
        s = s.replace(b, b + '    bmmo_diag_ck_print();\n')
        s = 'void bmmo_diag_ck_reset();\nvoid bmmo_diag_ck_print();\n' + s
        host.write_text(s, encoding='utf-8', newline='\n')
        print('studio host patched')
