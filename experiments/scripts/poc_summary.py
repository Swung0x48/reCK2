"""Compact-frame PoC timing: per (scene, config) the minimum per-call TSC cycles of Gameplay_Energy over the rounds.
usage: poc_summary.py DIR"""
import glob
import os
import re
import sys

runs = {}
for path in glob.glob(os.path.join(sys.argv[1], '*.err')):
    m = re.match(r'(?:r(\d+)_)?(\w+?)_m(\d+)_o(\d+)_e(\d+)_(.+)\.err$', os.path.basename(path))
    if not m:
        continue
    text = open(path, encoding='utf-8', errors='replace').read()
    per = re.search(r'diag root: \S+ calls=(\d+) cycles=(\d+) per_call=([\d.]+)', text)
    pair = re.search(r'diag tsc pair: min=(\d+) avg=([\d.]+)', text)
    split = re.search(r'diag root compact: calls=(\d+) per_call=([\d.]+) other_calls=(\d+) other_per_call=([\d.]+)', text)
    compact = re.search(r'ck compact: opt=\d+ compact=(\d+) deducts=(\d+) enters=(\d+) leaves=(\d+) violations=(\d+) guardfails=(\d+)', text)
    if not per:
        continue
    key = (m.group(6), int(m.group(3)), int(m.group(4)))
    runs.setdefault(key, []).append((float(per.group(3)), int(per.group(1)), compact.groups() if compact else None,
                                     float(pair.group(2)) if pair else 0.0, float(split.group(2)) if split else None,
                                     int(split.group(3)) if split else 0, float(split.group(4)) if split else 0.0))
TSC_GHZ = 3.418
for key in sorted(runs):
    vals = sorted(v[0] for v in runs[key])
    calls = runs[key][0][1]
    compact = runs[key][0][2]
    cvals = sorted(v[4] for v in runs[key] if v[4] is not None)
    extra = ''
    if cvals:
        extra = '  compact frames only: min %.1f cycles (%.1f ns) [%s], other frames %d at %.0f' % (
            cvals[0], cvals[0] / TSC_GHZ, ' '.join('%.0f' % v for v in cvals), runs[key][0][5], min(v[6] for v in runs[key]))
    print('%-8s mode %d opt %2d  all frames: min %7.1f cycles (%6.1f ns) [%s]%s' % (
        key[0].replace('session_1_', '').replace('session_2_', '')[:8], key[1], key[2], vals[0], vals[0] / TSC_GHZ,
        ' '.join('%.0f' % v for v in vals), extra))
