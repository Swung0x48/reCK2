"""Diag only, on top of patch_simtool_timing.py: CK's per-frame counters (reset in CKTimeManager::PreProcess)
summed over the frames instead of a first/last difference."""
import sys

path = sys.argv[1]
s = open(path, encoding='utf-8').read()
a = '            diag_behavior_ms += context->m_Stats.TotalBehaviorExecution;\n'
assert s.count(a) == 1
s = s.replace(a, a +
    '            diag_beh += context->m_Stats.BehaviorsExecuted; diag_bb += context->m_Stats.BuildingBlockExecuted;\n'
    '            diag_links += context->m_Stats.BehaviorLinksParsed; diag_objs += context->m_Stats.ActiveObjectsExecuted;\n')
b = '        double diag_tick_ms = 0, diag_process_ms = 0, diag_behavior_ms = 0;\n'
assert s.count(b) == 1
s = s.replace(b, b + '        long long diag_beh = 0, diag_bb = 0, diag_links = 0, diag_objs = 0;\n')
c = ('                     context->m_Stats.BehaviorsExecuted - diag_beh0, context->m_Stats.BuildingBlockExecuted - diag_bb0,\n'
     '                     context->m_Stats.BehaviorLinksParsed - diag_links0, played);\n')
assert s.count(c) == 1
s = s.replace(c, '                     (int) diag_beh, (int) diag_bb, (int) diag_links, played);\n'
                 '        std::fprintf(stderr, "diag: per frame behaviors=%.1f building_blocks=%.1f links=%.1f active_objects=%.1f\\n",\n'
                 '                     double(diag_beh) / played, double(diag_bb) / played, double(diag_links) / played,\n'
                 '                     double(diag_objs) / played);\n')
open(path, 'w', encoding='utf-8', newline='\n').write(s)
print('patched')
