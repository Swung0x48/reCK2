"""The script phase of timed runs, from OUT/script_profile.json (--script-profile total|scripts).
  python script_times.py RUNS_DIR BUILD TAG [--roots N]
RUNS_DIR holds <build>-<tag>-total-r<i>/ and <build>-<tag>-scripts-r<i>/ . The total is the median of the runs
without per-script clocks; a script's time is its median over the per-script runs, less one clock read per execution."""
import argparse, collections, json, statistics
from pathlib import Path

from script_groups import group

ap = argparse.ArgumentParser()
ap.add_argument('dir', type=Path); ap.add_argument('build'); ap.add_argument('tag'); ap.add_argument('--roots', type=int, default=0)
a = ap.parse_args()
load = lambda mode: [json.loads((d / 'script_profile.json').read_text(encoding='utf-8', errors='replace'))
                     for d in sorted(a.dir.glob(f'{a.build}-{a.tag}-{mode}-r*'))]
total, scripts = load('total'), load('scripts')
med = statistics.median
print(f'== {a.build} {a.tag}')
for part in ('hidden_ticks', 'frames'):
    runs = [r[part]['phase_ms'] for r in total]
    print(f'{part}: {total[0][part]["frames"]} ticks, script phase {med(runs):.1f} ms  runs {[round(x, 1) for x in runs]}')
    if not scripts: continue
    timed = med([r[part]['phase_ms'] for r in scripts])
    roots = collections.defaultdict(lambda: [[0.0] * 3 for _ in scripts])   # name -> per run [ms, hulls, files]
    count, copies = collections.Counter(), collections.Counter()
    for i, r in enumerate(scripts):
        for s in r[part]['scripts']:
            m = roots[s['script'].strip()][i]
            m[0] += s['ms'] - s['executions'] * r['clock_read_ns'] * 1e-6; m[1] += s['hulls_ms']; m[2] += s['files_ms']
            if i == 0: count[s['script'].strip()] += s['executions']; copies[s['script'].strip()] += 1
    ms = {n: [med([run[k] for run in m]) for k in range(3)] for n, m in roots.items()}
    print(f'  timed run {timed:.1f} ms; all roots {sum(m[0] for m in ms.values()):.1f} ms, '
          f'outside them {med(runs) - sum(m[0] for m in ms.values()):.1f} ms; {sum(count.values())} executions')
    sums = collections.defaultdict(lambda: [0.0] * 3)
    for n, m in ms.items():
        for k in range(3): sums[group(n)][k] += m[k]
    for g, m in sorted(sums.items(), key=lambda x: -x[1][0]):
        print(f'  {g:24s}{m[0]:8.1f} ms' + (f'  = hulls {m[1]:.1f} + files {m[2]:.1f} + rest {m[0] - m[1] - m[2]:.1f}' if m[1] + m[2] > 0 else ''))
    for n, m in sorted(ms.items(), key=lambda x: -x[1][0])[:a.roots]:
        print(f'    {m[0]:8.2f} ms {count[n]:7d} x{copies[n]:<3d} {1e6 * m[0] / max(1, count[n]):8.0f} ns  {n}  ({group(n)})')
