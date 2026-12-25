"""The three clocks and the two numbers of a timing session (docs/impl/script-goal.md), beside ballance-tas's own.
  python compare_scripts.py RUNS_DIR BUILD[,BUILD ..] [--rows N] [--tags SR01,HS01,HS12] [--clocks]
RUNS_DIR holds <build>-<tag>-<total|scripts>-r<i>/script_profile.json, bt-<tag>-total-r<i>/out.txt (ballance-tas's
--ballance-runtime output, its profile on) and btplain-<tag>-total-r<i>/out.txt (the same without its profile).
Times are ms, medians; all copies of a script together.
The clocks: load, reset and host of done.json and of btplain, and their sum, all from the making of the engine to the
end of the TAS; and the whole process of the same runs, from its start to its exit, out of the timing queue's log.txt beside
RUNS_DIR, which has 10 ms steps. nan: a player from before the clocks, or no log. --clocks: only these, which need no runs
but <build>-<tag>-total and btplain. Which side is faster, only the whole process says: the sum leaves out much more of ours,
and the three do not split the work alike, our host is without the files and hulls its scripts ask for (docs/impl/own-player-gate.md).
Actual: the whole script phase as run, from runs without per-script clocks. Like for like: a script's time without
building hulls and loading files (the other side reads both from tables) and without one clock read per execution, which
is what the timing puts into it. Which scripts do the same work on both sides: script_groups.py.
The other side's times still hold its profile's cost, so every ratio is a lower bound; the lines `its profile` and
`actual, its profile taken off` say how much that can be."""
import argparse, collections, json, math, re, statistics
from pathlib import Path

from script_groups import group

med = statistics.median
CLOCKS = ('load', 'reset', 'host')


def whole(folder):
    """{run: ms of its whole process}; a run that was done again counts once, by its last time"""
    log = folder.resolve().parent / 'log.txt'
    text = log.read_text(errors='replace') if log.exists() else ''
    return {name: 1000 * float(s) for name, s in re.findall(r' run (\S+) exit 0 .* seconds ([\d.]+)', text)}


def clocks(folder, build, tag, process):
    """load, reset, host, their sum, the whole process; build None: ballance-tas"""
    runs = []
    for d in folder.glob(f'{build or "btplain"}-{tag}-total-r*'):
        out = json.loads((d / ('done.json' if build else 'out.txt')).read_text())
        one = [1000 * out.get(f'{c}_seconds', math.nan) if build else out[f'{c}_ms'] for c in CLOCKS]
        runs.append(one + [sum(one), process.get(d.name, math.nan)])
    return [med(one) for one in zip(*runs)]


def ours(folder, build, tag):
    """actual total, {script: like-for-like ms}, {script: executions}, hulls and files."""
    runs = {m: [json.loads((d / 'script_profile.json').read_text(encoding='utf-8', errors='replace'))
                for d in sorted(folder.glob(f'{build}-{tag}-{m}-r*'))] for m in ('total', 'scripts')}
    total = med(r['frames']['phase_ms'] for r in runs['total'])
    ms, count, apart = collections.defaultdict(list), collections.Counter(), []
    for r in runs['scripts']:
        one = collections.Counter()
        clock = r['clock_read_ns'] * 1e-6
        for s in r['frames']['scripts']: one[s['script'].strip()] += s['ms'] - s['hulls_ms'] - s['files_ms'] - s['executions'] * clock
        for name, v in one.items(): ms[name].append(v)
        apart.append(sum(s['hulls_ms'] + s['files_ms'] for s in r['frames']['scripts']))
    for s in runs['scripts'][0]['frames']['scripts']: count[s['script'].strip()] += s['executions']
    return total, {n: med(v) for n, v in ms.items()}, count, med(apart)


def theirs(folder, tag):
    totals, load, ms, count = [], [], collections.defaultdict(list), collections.Counter()
    for d in sorted(folder.glob(f'bt-{tag}-total-r*')):
        out = json.loads((d / 'out.txt').read_text()); profile = out['runtime_profile']
        phase = {p['phase']: p['total_ms'] for p in profile['phases']}
        totals.append(phase['run_gameplay'] + phase['apply_transitions']); load.append(out['load_ms'])
        one = collections.Counter()
        for s in profile['scripts']: one[s['name'].strip()] += s['total_ms']
        for name, v in one.items(): ms[name].append(v)
        count = collections.Counter()
        for s in profile['scripts']: count[s['name'].strip()] += s['calls']
    host = [med(json.loads((d / 'out.txt').read_text())['host_ms'] for d in folder.glob(f'{b}-{tag}-total-r*')) for b in ('bt', 'btplain')]
    return med(totals), {n: med(v) for n, v in ms.items()}, count, med(load), host[0] - host[1]


ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
ap.add_argument('dir', type=Path); ap.add_argument('builds'); ap.add_argument('--rows', type=int, default=0)
ap.add_argument('--tags', default='SR01,HS01,HS12'); ap.add_argument('--clocks', action='store_true')
a = ap.parse_args()
builds = a.builds.split(',')
process = whole(a.dir)
for tag in a.tags.split(','):
    line = lambda name, values, rest='': print(f'  {name:36s}' + ''.join(f'{v:12.2f}' for v in values) + rest)
    print(f'== {tag:34s}' + ''.join(f'{b[:11]:>12s}' for b in builds + ['ballance-tas']))
    for name, values in zip((*CLOCKS, 'sum of the three', 'whole process'), zip(*[clocks(a.dir, b, tag, process) for b in [*builds, None]])): line('clock: ' + name, values)
    if a.clocks: continue
    sides = [ours(a.dir, b, tag) for b in builds] + [theirs(a.dir, tag)]
    line('actual script phase', [s[0] for s in sides])
    line('actual, its profile taken off', [s[0] for s in sides[:-1]] + [sides[-1][0] - sides[-1][4]], f'   its profile {sides[-1][4]:.1f} ms')
    line('hulls and files / load outside', [s[3] for s in sides])
    names = set().union(*(s[1] for s in sides))
    for g in sorted({group(n) for n in names}): line(g, [sum(v for n, v in s[1].items() if group(n) == g) for s in sides])
    line('the two `same` together', [sum(v for n, v in s[1].items() if group(n).startswith('same')) for s in sides])
    line('outside the scripts', [s[0] - sum(s[1].values()) - s[3] for s in sides[:-1]] + [sides[-1][0] - sum(sides[-1][1].values())])
    for n in sorted(names, key=lambda n: -max(s[1].get(n, 0) for s in sides))[:a.rows]:
        line('  ' + n[:34], [s[1].get(n, 0) for s in sides], f'   {sides[0][2][n]:7d} / {sides[-1][2][n]:6d} runs   {group(n)}')
