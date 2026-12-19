"""Two replay journals of one session (SimTool --write-journal), tick by tick: every field of each TICK record but
its wall stamp must be equal (the world and pose hashes among them).  usage: rw_same.py A.bmjs B.bmjs"""
import os
import sys

sys.path.insert(0, 'D:/repos/BallanceMMO-strip/scripts')
import journal_trace as jt  # noqa: E402

a, b = (jt.read_journal(p) for p in sys.argv[1:3])
ra = {g.record['tick']: g.record for g in a.ticks if g.record}
rb = {g.record['tick']: g.record for g in b.ticks if g.record}
keys = sorted(k for k in next(iter(ra.values())) if k != 'ms')
diff = [t for t in sorted(set(ra) & set(rb)) if any(ra[t].get(k) != rb[t].get(k) for k in keys)]
print('%s: ticks %d / %d, common %d, differing %d%s; fields compared: %s' % (
    os.path.basename(sys.argv[1]), len(ra), len(rb), len(set(ra) & set(rb)), len(diff),
    ' (first at tick %d)' % diff[0] if diff else '', ' '.join(keys)))
