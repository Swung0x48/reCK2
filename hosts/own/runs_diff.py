"""Did every behaviour run as often? For two runs of one TAS for the same needs (docs/impl/own-player-gate.md).
  python runs_diff.py REFERENCE NEW     two files runs.tsv of --script-profile runs: id, runs, name
Exit status 0: all the same; 1: not; 2: nothing to compare."""
import sys


def runs(path):
    """{(id, name): how often it ran}"""
    with open(path, encoding='utf-8', errors='replace', newline='') as f:
        rows = [line.rstrip('\n').split('\t', 2) for line in f]
    if not rows: raise ValueError(f'{path} counts nothing')
    return {(int(i), name): int(n) for i, n, name in rows}


def differences(reference, new):
    """(the behaviours that differ as lines, how many there are in both together, all runs of the reference)"""
    a, b = runs(reference), runs(new); keys = sorted({*a, *b})
    return [f'{i} {name}: {a.get((i, name), 0)} runs / {b.get((i, name), 0)}' for i, name in keys if a.get((i, name)) != b.get((i, name))], \
        len(keys), sum(a.values())


if __name__ == '__main__':
    if len(sys.argv) != 3: sys.exit(__doc__)
    try: found, count, total = differences(*sys.argv[1:])
    except (OSError, ValueError) as e: print(e); sys.exit(2)
    print(f'{len(found)} of {count} behaviours differ, {total} runs in the reference', *found, sep='\n  ')
    sys.exit(1 if found else 0)
