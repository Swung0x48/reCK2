# -*- coding: utf-8 -*-
"""Checks an oracle trace against itself, without any scheduler.

    python check_trace.py <trace file>

For every root: start from the mirror of its struct block, apply every
recorded change in order (x, c, p and tail lines), and compare with the
closing mirror. A difference means the exporter or this reader is wrong, not
the scheduler (n1-core.md S9). Also compares its own counts with the stats
line. The lines a newer exporter adds after a call line (dt, s, msg; H9) must
follow a call, and an s line must name an object outside the root's current
structure. Prints the counts and every problem found.
Format: docs/spec/oracle-trace.md.
"""
import sys


def main():
    if len(sys.argv) != 2:
        sys.exit(__doc__)
    state = {}      # root -> list of values (hex strings), None while unknown
    kinds = {}      # root -> list of item kinds
    dropped = set()
    finished = set()    # roots that had their final
    counts = dict(roots=0, execs=0, calls=0, calls_outside=0, rewrites=0, breaks=0, edited=0,
                  drops=0, gone=0, untraced=0, finals=0, finals_ok=0, finals_none=0, changes=0,
                  reads=0, messages=0, calltimes=0)
    walk_ids = {}   # root -> CK_IDs of the entries of its last structure block
    problems = []
    header = []
    stats = None
    ended = False

    def problem(lineno, text):
        if len(problems) < 50:
            problems.append("line %d: %s" % (lineno, text))
        else:
            problems.append(None)

    with open(sys.argv[1], encoding="ascii") as f:
        lines = f.read().split("\n")
    i = 0
    cur = None          # root of the open record
    cur_kind = None     # 'exec', 'tail' or 'final'
    cur_broken = False  # the open record had a break line
    after_call = False  # the last line of the open record was a call line or one that follows it
    final_root = None
    final_items = None

    def read_mirror(start, lineno):
        # "mirror <n>" then n "m" lines then "endmirror"
        n = int(lines[start].split("\t")[1])
        vals, ks = [], []
        for k in range(n):
            parts = lines[start + 1 + k].split("\t")
            if parts[0] != "m" or int(parts[1]) != k:
                problem(start + 2 + k, "bad mirror line")
                return None, None, start + 1 + n + 1
            ks.append(int(parts[2]))
            vals.append(parts[3])
        if lines[start + 1 + n] != "endmirror":
            problem(start + 2 + n, "missing endmirror")
        return vals, ks, start + 1 + n + 1

    def apply(root, idx, value, lineno, fresh):
        s = state.get(root)
        if s is None:
            return
        if not 0 <= idx < len(s):
            problem(lineno, "item %d out of range for root %d" % (idx, root))
            state[root] = None
            return
        if fresh and s[idx] == value:
            # x and p lines are against the state the records reconstruct; c
            # lines against a walk that includes unrecorded scheduler work
            problem(lineno, "change to the value the item already has")
        s[idx] = value
        counts["changes"] += 1

    while i < len(lines):
        line = lines[i]
        lineno = i + 1
        if not line:
            i += 1
            continue
        parts = line.split("\t")
        tag = parts[0]
        follows_call = after_call
        after_call = tag in ("call", "dt", "s", "msg")
        if tag in ("reck2-oracle-trace", "switch", "env", "sort"):
            header.append(line)
        elif tag == "max_iteration":
            pass
        elif tag == "untraced":
            counts["untraced"] += 1
        elif tag == "type":
            pass
        elif tag == "root":
            counts["roots"] += 1
        elif tag == "exec":
            cur = int(parts[1])
            cur_kind = "exec"
            cur_broken = False
            counts["execs"] += 1
            if cur in dropped:
                problem(lineno, "record of a dropped root")
        elif tag == "struct":
            if parts[1] == "rewrite":
                counts["rewrites"] += 1
            ids = set()
            while lines[i] != "endstruct":
                i += 1
                f = lines[i].split("\t")
                if len(f) > 2 and f[0] != "X" and f[2].startswith("id="):
                    ids.add(int(f[2][3:]))
            walk_ids[cur] = ids
            vals, ks, nxt = read_mirror(i + 1, i + 2)
            state[cur], kinds[cur] = vals, ks
            i = nxt
            continue
        elif tag in ("x", "c", "p"):
            if tag == "x" and cur_kind == "exec" and state.get(cur) is None and cur not in kinds:
                problem(lineno, "change before any structure")
            apply(cur, int(parts[1]), parts[2], lineno, tag != "c")
        elif tag == "call":
            counts["calls"] += 1
            item = int(parts[2])
            if item < 0:
                counts["calls_outside"] += 1
            elif state.get(cur) is not None and kinds[cur][item] != 0:
                problem(lineno, "call names item %d, which is not a behaviour" % item)
        elif tag in ("dt", "s", "msg"):
            if not follows_call or cur_kind != "exec":
                problem(lineno, "%s line not after a call line" % tag)
            counts[{"dt": "calltimes", "s": "reads", "msg": "messages"}[tag]] += 1
            if tag == "s" and int(parts[1]) in walk_ids.get(cur, ()):
                problem(lineno, "s line for CK_ID %s, an entry of the root's structure" % parts[1])
        elif tag == "break":
            counts["breaks"] += 1
            cur_broken = True
            state[cur] = None   # unknown until the next struct block
        elif tag == "edited":
            counts["edited"] += 1
        elif tag == "end":
            if cur in finished and not cur_broken:
                # only a record whose root was destroyed during it follows the final
                problem(lineno, "record after the final of root %d without a break" % cur)
            cur = None
            cur_kind = None
        elif tag == "drop":
            counts["drops"] += 1
            dropped.add(int(parts[1]))
        elif tag == "tail":
            cur = int(parts[1])
            cur_kind = "tail"
        elif tag == "final":
            root = int(parts[1])
            counts["finals"] += 1
            if root in finished or root in dropped:
                problem(lineno, "second final, or final of a dropped root %d" % root)
            finished.add(root)
            if parts[2] == "gone":
                counts["gone"] += 1
            if parts[2] == "none":
                counts["finals_none"] += 1
                i += 1
                continue
            vals, ks, nxt = read_mirror(i + 1, i + 2)
            have = state.get(root)
            if have is None:
                problem(lineno, "root %d: no known state to compare with its closing mirror" % root)
            elif kinds.get(root) != ks:
                problem(lineno, "root %d: closing mirror has other item kinds" % root)
            elif have != vals:
                diff = [k for k in range(min(len(have), len(vals))) if have[k] != vals[k]]
                problem(lineno, "root %d: closing mirror differs (%d items of %d/%d, first %s)" %
                        (root, len(diff), len(have), len(vals), diff[:1]))
            else:
                counts["finals_ok"] += 1
            cur = None
            i = nxt
            continue
        elif tag == "stats":
            stats = line
        elif tag == "endtrace":
            ended = True
        else:
            problem(lineno, "unknown line %r" % line[:40])
        i += 1

    for h in header:
        print(h)
    print("counts", " ".join("%s=%d" % kv for kv in counts.items()))
    print(stats or "no stats line (the run did not close the trace)")
    if not ended:
        print("PROBLEM: no endtrace line")
    if stats:
        for kv in stats.split("\t")[1:]:
            key, value = kv.split("=")
            if key in counts and counts[key] != int(value):
                problems.append("stats %s=%s, the file has %d" % (key, value, counts[key]))
    if ended and counts["roots"] - counts["drops"] != counts["finals"]:
        problems.append("%d roots, %d dropped, but %d finals" % (counts["roots"], counts["drops"], counts["finals"]))
    shown = [p for p in problems if p]
    for p in shown:
        print("PROBLEM:", p)
    if len(shown) < len(problems):
        print("PROBLEM: ... %d more" % (len(problems) - len(shown)))
    print("SELF-CHECK", "OK" if not problems and ended else "FAILED")
    sys.exit(0 if not problems and ended else 1)


if __name__ == "__main__":
    main()
