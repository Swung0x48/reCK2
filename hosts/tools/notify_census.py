"""Who told every root script what, from runs with --script-notify-stats (hosts/README.md).

    notify_census.py OUT... [--script NAME]... [--least N]

OUT is the --out folder of one run, or a folder of such folders. Scripts of one name are added up. Of every 100
executions, in how many had somebody said "moved" since the one before, by who said it (`by OWN` before that: how many
times per execution a block says it of itself); `now`: how many would find their
stored entry in place today; `own`: how many, once a block writing itself is not reported; `edited`, `relocated`: the
executions before which code would be compiled or linked again. --script lists everybody who tells that script something.
Where OUT has script_profile.json too, the executions must agree with it."""
import argparse, json, sys
from collections import Counter, defaultdict
from itertools import product
from pathlib import Path

ap = argparse.ArgumentParser()
ap.add_argument('out', nargs='+', type=Path)
ap.add_argument('--script', action='append', default=[])
ap.add_argument('--least', type=int, default=1000)
args = ap.parse_args()
runs = [f for o in args.out for f in ([o] if (o / 'script_notify.json').exists() else sorted(o.iterdir())) if (f / 'script_notify.json').exists()]
assert runs, 'no run has script_notify.json'

executions, frames_moved, frames_edited, since = Counter(), Counter(), Counter(), defaultdict(Counter)
told, arrays, unused, everyone = defaultdict(Counter), Counter(), Counter(), Counter()
frames = wrong = 0
for run in runs:
    d = json.loads((run / 'script_notify.json').read_text(encoding='utf-8', errors='replace'))
    messages, writers = d['messages'], d['writers']
    frames += d['frames']

    def said(m, w, place, block):
        steps = d['places'][place]
        return messages[m], writers[w], d['prototypes'][block] if block >= 0 else '-', ' < '.join(steps[:5])

    here = Counter()
    for s in d['scripts']:
        name = s['script']
        here[name] += s['executions']
        frames_moved[name] += s['frames_moved']
        frames_edited[name] += s['frames_edited']
        for bits, n in s['since']:
            since[name][frozenset((m, w) for i, (m, w) in enumerate(product(messages, writers)) if bits >> i & 1) | ({('new', '')} if bits >> 63 else set())] += n
        for *source, n in s['sources']:
            told[name][said(*source)] += n
            everyone[said(*source)[:2]] += n
    executions += here
    for name, place, n in d['arrays']: arrays[name, d['places'][place][0]] += n
    for *source, n in d['unused']: unused[said(*source)[:2]] += n
    if (run / 'script_profile.json').exists():
        other = Counter()
        for s in json.loads((run / 'script_profile.json').read_text(encoding='utf-8', errors='replace'))['frames']['scripts']: other[s['script']] += s['executions']
        wrong += sum(here[n] != other[n] for n in here | other)

if not executions.total(): sys.exit('no execution was counted: the player did not know the names of its functions')
print(f'{len(runs)} runs, {frames} frames, {sum(executions.values())} executions; scripts whose executions differ from the profile: {wrong}')
SHORT = ['same block', 'same script', 'other script', 'messages', 'physics', 'activation', 'host']


def row(name, sets):
    all_ = sum(sets.values())
    share = lambda test: 100 * sum(n for s, n in sets.items() if test(s)) / all_
    stale = lambda s: any(m in ('edited', 'relocated', 'deleted', 'new') for m, _ in s)
    moved = [share(lambda s, w=w: ('moved', w) in s) for w in SHORT]
    now = share(lambda s: not stale(s) and not any(m == 'moved' for m, _ in s))
    own = share(lambda s: not stale(s) and not any(m == 'moved' and w != 'same block' for m, w in s))
    count = lambda *kinds: sum(n for s, n in sets.items() if any(m in kinds for m, _ in s))
    writes = sum(n for (m, w, *_), n in told[name].items() if (m, w) == ('moved', 'same block')) / all_
    print(f'{name[:34]:34} {all_:9} {writes:7.1f}', *(f'{v:7.2f}' for v in moved), f'{now:7.2f} {own:7.2f} {count("edited", "deleted", "new"):7} {count("relocated"):7} {frames_moved[name]:9} {frames_edited[name]:7}')


print(f'{"script":34} {"runs of it":>9} {"by OWN":>7}', *(f'{w.split()[-1] if w != "same block" else "OWN":>7}' for w in SHORT), f'{"now %":>7} {"own %":>7} {"edited":>7} {"relocat":>7} {"fr moved":>9} {"fr edit":>7}')
for name, n in executions.most_common():
    if n >= args.least or name in args.script: row(name, since[name])
total = Counter()
for sets in since.values(): total.update(sets)
for sources in list(told.values()): told['all'].update(sources)
frames_moved['all'], frames_edited['all'] = sum(frames_moved.values()), sum(frames_edited.values())
row('all', total)

print('\nmessages by kind and writer:', ', '.join(f'{m} by {w} {n}' for (m, w), n in everyone.most_common()))
print('messages about what no script uses:', ', '.join(f'{m} by {w} {n}' for (m, w), n in unused.most_common()))
print('arrays:')
by_function = defaultdict(Counter)
for (name, function), n in arrays.items(): by_function[function][name] += n
for function, names in sorted(by_function.items()): print(f'  {function:34} {sum(names.values()):7}  {len(names)} arrays, most: {names.most_common(3)}')
for name in args.script:
    print(f'\n{name}: who says what')
    for source, n in told[name].most_common():
        if source[1] != 'interpreter': print(f'  {n:9} ', '  '.join(source))
