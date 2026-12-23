"""Do two runs execute the same objects' scripts in the same order, tick by tick?  (OUT/activity.txt of --activity-log)

    python activity_diff.py REF NEW [--without REGEX]

REF and NEW are run folders, or folders of such (gate_host.py). Objects whose name the pattern finds are left out of
both, and so are the changes it finds, written "OBJECT: on SCRIPT" or "OBJECT: off SCRIPT". Compared: the active objects
in their order and which of their root scripts are active, whenever either changes; full states taken now and then do not
see an object that was active for two ticks only. Exit 0: the same."""
import argparse, re, sys
from pathlib import Path


def steps(path, without):
    """[(frame, what changed)] without the objects left out."""
    names, order, out = {}, None, []
    for line in path.read_text(encoding='latin-1').splitlines():
        kind, first, rest = (line.split(' ', 2) + [''])[:3]
        if kind == 'N': names[first] = rest
        elif kind == 'S':
            owner, what = rest.split(' ', 1)
            if not without.search(line := f'{names[owner]}: {what}'): out.append((int(first), line))
        else:
            now = [names[i] + '#' + i for i in rest.split() if not without.search(names[i])]
            if now != order: order = now; out.append((int(first), 'order: ' + ', '.join(now)))
    return out


a = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
a.add_argument('ref', type=Path); a.add_argument('new', type=Path); a.add_argument('--without', type=re.compile, default=re.compile('(?!)'))
a = a.parse_args()
runs = sorted(p.parent.relative_to(a.ref) for p in [*a.ref.glob('activity.txt'), *a.ref.glob('*/activity.txt')])
bad = 0
for run in runs:
    x, y = (steps(side / run / 'activity.txt', a.without) for side in (a.ref, a.new))
    if x == y: continue
    bad += 1
    at = next((i for i, (p, q) in enumerate(zip(x, y)) if p != q), min(len(x), len(y)))
    print(f'DIFFERENT {run}', *(f'  {side}: ' + ('nothing more' if at == len(s) else 'frame %d, %s' % s[at]) for side, s in (('ref', x), ('new', y))), sep='\n')
print(f'{len(runs)} runs compared, {bad} different')
sys.exit(bad != 0 or not runs)
