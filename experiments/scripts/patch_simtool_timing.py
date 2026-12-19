"""Diag only: sum Ballanced's own per-frame timers in SimTool --tas (no CK profiling switched on).

CKContext::Process always measures ProcessTime (whole Process: managers' pre/post + behaviour manager), and
CKBehaviorManager::Execute always measures TotalBehaviorExecution (activation pass + every script). The
counters BehaviorsExecuted / BuildingBlockExecuted / BehaviorLinksParsed are always incremented.
"""
import sys

path = sys.argv[1]
s = open(path, encoding='utf-8').read()
tick = '            if (!engine.tick(error)) { std::fprintf(stderr, "frame %zu failed: %s\\n", f, error.c_str()); return 1; }\n'
assert s.count(tick) == 1, 'tick line'
s = s.replace(tick,
    '            const auto diag_t0 = std::chrono::steady_clock::now();\n'
    + tick +
    '            diag_tick_ms += std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - diag_t0).count();\n'
    '            diag_process_ms += context->m_Stats.ProcessTime;\n'
    '            diag_behavior_ms += context->m_Stats.TotalBehaviorExecution;\n')

loop = '        for (size_t f = 0; f < frames.size() && !finished; ++f) {\n            if (static_cast<int>(f) == args.tas_reset_frame && physics) {\n'
assert s.count(loop) == 1, 'loop'
s = s.replace(loop,
    '        double diag_tick_ms = 0, diag_process_ms = 0, diag_behavior_ms = 0;\n'
    '        const int diag_beh0 = context->m_Stats.BehaviorsExecuted, diag_bb0 = context->m_Stats.BuildingBlockExecuted,\n'
    '                  diag_links0 = context->m_Stats.BehaviorLinksParsed;\n'
    + loop)

end = '        const double secs = std::chrono::duration<double>(std::chrono::steady_clock::now() - started).count();\n'
assert s.count(end) == 1, 'end'
s = s.replace(end, end +
    '        std::fprintf(stderr, "diag: tick_ms=%.3f process_ms=%.3f behavior_ms=%.3f managers_ms=%.3f outside_process_ms=%.3f "\n'
    '                     "behaviors=%d building_blocks=%d links=%d frames=%zu\\n", diag_tick_ms, diag_process_ms, diag_behavior_ms,\n'
    '                     diag_process_ms - diag_behavior_ms, diag_tick_ms - diag_process_ms,\n'
    '                     context->m_Stats.BehaviorsExecuted - diag_beh0, context->m_Stats.BuildingBlockExecuted - diag_bb0,\n'
    '                     context->m_Stats.BehaviorLinksParsed - diag_links0, played);\n')
open(path, 'w', encoding='utf-8', newline='\n').write(s)
print('patched')
