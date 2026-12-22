"""The two numbers of a timing session (docs/impl/script-goal.md), beside ballance-tas's own per-script times.
  python compare_scripts.py RUNS_DIR BUILD[,BUILD ..] [--rows N] [--tags SR01,HS01,HS12]
RUNS_DIR holds <build>-<tag>-<total|scripts>-r<i>/script_profile.json and bt-<tag>-total-r<i>/out.txt (ballance-tas's
--ballance-runtime output, its profile on). Times are ms, medians; all copies of a script together.
Actual: the whole script phase as run. Like for like: a script's time without building hulls and loading files (the
other side reads both from tables), scaled to the actual total. Only the groups `same` do the same work on both sides."""
import argparse, collections, json, re, statistics
from pathlib import Path

GROUPS = [   # first match wins
    ('load', r'^(Levelinit|Loading_|Delete_LoadID|.*_Init$|Gameplay_Refresh|Music_Init)'),
    ('menu, tutorial', r'^(Menu_|Gameplay_Tutorial)'),
    ('reset of ball pieces', r'^Ball_ResetPieces'),           # not timed over there
    ('orbit of the points', r'^P_Extra_Point_MF'),            # here the points are also moved
    ('same, was mixed', r'^(Gameplay_Energy|P_Extra_Life_MF)'),   # like the other side once --unwatched is on
    ('display, sound', r'^(Sound_M|Music_M|Gameplay_Sky|Gameplay_Blitz|Ball_(Shadow|Lightning|PaperWind)|BallParticle|'
                       r'P_Extra_Life (Anim|_Part)|P_Extra_Life_Part|P_Extra_Point_(Ball_Hit)?Frame|P_Modul_18_Particle|'
                       r'PC_TwoFlames_(Center|Small)|PS_FourFlames_Flame)'),
    ('same', r'.'),
]
med = statistics.median


def group(name): return next(g for g, rx in GROUPS if re.search(rx, name))


def ours(folder, build, tag):
    """actual total, {script: like-for-like ms}, {script: executions}, hulls and files."""
    runs = {m: [json.loads((d / 'script_profile.json').read_text(encoding='utf-8', errors='replace'))['frames']
                for d in sorted(folder.glob(f'{build}-{tag}-{m}-r*'))] for m in ('total', 'scripts')}
    total = med(r['phase_ms'] for r in runs['total'])
    scale = total / med(r['phase_ms'] for r in runs['scripts'])
    ms, count, apart = collections.defaultdict(list), collections.Counter(), []
    for r in runs['scripts']:
        one = collections.Counter()
        for s in r['scripts']: one[s['script'].strip()] += s['ms'] - s['hulls_ms'] - s['files_ms']
        for name, v in one.items(): ms[name].append(v)
        apart.append(sum(s['hulls_ms'] + s['files_ms'] for s in r['scripts']))
    for s in runs['scripts'][0]['scripts']: count[s['script'].strip()] += s['executions']
    return total, {n: med(v) * scale for n, v in ms.items()}, count, med(apart) * scale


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
    return med(totals), {n: med(v) for n, v in ms.items()}, count, med(load)


ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
ap.add_argument('dir', type=Path); ap.add_argument('builds'); ap.add_argument('--rows', type=int, default=0)
ap.add_argument('--tags', default='SR01,HS01,HS12')
a = ap.parse_args()
builds = a.builds.split(',')
for tag in a.tags.split(','):
    sides = [ours(a.dir, b, tag) for b in builds] + [theirs(a.dir, tag)]
    line = lambda name, values, rest='': print(f'  {name:36s}' + ''.join(f'{v:12.2f}' for v in values) + rest)
    print(f'== {tag:34s}' + ''.join(f'{b[:11]:>12s}' for b in builds + ['ballance-tas']))
    line('actual script phase', [s[0] for s in sides])
    line('hulls and files / load outside', [s[3] for s in sides])
    names = set().union(*(s[1] for s in sides))
    for g in sorted({group(n) for n in names}): line(g, [sum(v for n, v in s[1].items() if group(n) == g) for s in sides])
    line('outside the scripts', [s[0] - sum(s[1].values()) - s[3] for s in sides[:-1]] + [sides[-1][0] - sum(sides[-1][1].values())])
    for n in sorted(names, key=lambda n: -max(s[1].get(n, 0) for s in sides))[:a.rows]:
        line('  ' + n[:34], [s[1].get(n, 0) for s in sides], f'   {sides[0][2][n]:7d} / {sides[-1][2][n]:6d} runs   {group(n)}')
