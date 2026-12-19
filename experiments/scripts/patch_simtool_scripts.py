"""Diag only, on top of the two other patches: with BMMO_DIAG_PROFILE=1, CK profiling on and the time of every
executed root script summed by "owner / script" (CK's own per-behaviour timers; they add overhead, so only the
proportions are meaningful)."""
import sys

path = sys.argv[1]
s = open(path, encoding='utf-8').read()
b = '        long long diag_beh = 0, diag_bb = 0, diag_links = 0, diag_objs = 0;\n'
assert s.count(b) == 1
s = s.replace(b, b +
    '        const bool diag_prof = std::getenv("BMMO_DIAG_PROFILE") && std::getenv("BMMO_DIAG_PROFILE")[0] == \'1\';\n'
    '        if (diag_prof) context->EnableProfiling(TRUE);\n'
    '        std::map<std::string, std::pair<double, long long>> diag_scripts;\n')
a = '            diag_links += context->m_Stats.BehaviorLinksParsed; diag_objs += context->m_Stats.ActiveObjectsExecuted;\n'
assert s.count(a) == 1
s = s.replace(a, a +
    '            if (diag_prof) {\n'
    '                const XObjectPointerArray& objs = context->GetBehaviorManager()->m_BeObjects;\n'
    '                for (int oi = 0; oi < objs.Size(); ++oi) {\n'
    '                    auto* obj = static_cast<CKBeObject*>(objs[oi]);\n'
    '                    if (!obj) continue;\n'
    '                    for (int k = 0; k < obj->GetScriptCount(); ++k) {\n'
    '                        CKBehavior* sc = obj->GetScript(k);\n'
    '                        if (!sc || !(sc->GetFlags() & CKBEHAVIOR_EXECUTEDLASTFRAME)) continue;\n'
    '                        std::string key = std::string(obj->GetName() ? obj->GetName() : "?") + " / " + (sc->GetName() ? sc->GetName() : "?");\n'
    '                        auto& e = diag_scripts[key];\n'
    '                        e.first += sc->GetLastExecutionTime();\n'
    '                        ++e.second;\n'
    '                    }\n'
    '                }\n'
    '            }\n')
c = '                     double(diag_objs) / played);\n'
assert s.count(c) == 1
s = s.replace(c, c +
    '        if (diag_prof) {\n'
    '            std::vector<std::pair<double, std::string>> v;\n'
    '            double total = 0;\n'
    '            for (auto& kv: diag_scripts) { v.emplace_back(kv.second.first, kv.first); total += kv.second.first; }\n'
    '            std::sort(v.rbegin(), v.rend());\n'
    '            std::fprintf(stderr, "diag: profiled root scripts total %.3f ms over %zu scripts\\n", total, v.size());\n'
    '            for (size_t i = 0; i < v.size() && i < 40; ++i)\n'
    '                std::fprintf(stderr, "diag-script: %9.3f ms %6lld frames  %s\\n", v[i].first, diag_scripts[v[i].second].second, v[i].second.c_str());\n'
    '        }\n')
if '#include <map>' not in s:
    s = '#include <map>\n' + s
open(path, 'w', encoding='utf-8', newline='\n').write(s)
print('patched')
