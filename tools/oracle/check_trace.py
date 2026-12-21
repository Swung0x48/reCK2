# -*- coding: utf-8 -*-
"""Checks an oracle trace against itself, without any scheduler.

    python check_trace.py <trace file>

For every root: start from the mirror of its struct block, apply every
recorded change in order (x, c, p and tail lines), and compare with the
closing mirror. A difference means the exporter or this reader is wrong, not
the scheduler (n1-core.md S9). Also compares its own counts with the stats
line. The lines a newer exporter adds after a call line (dt, s, msg; H9) must
follow a call, and an s line must name an object outside the root's current
structure. Frame records (H10a) must come outside the records, a frame's
lines in the order frame, pass, order, endframe; the records with in=- between
a pass and its order line must have the frame's tick and be, in order, the
order line's scripts that a root line names (dropped roots left out). Prints
the counts and every problem found.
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
                  reads=0, messages=0, calltimes=0, frames=0, flags=0, objnext=0, sends=0, delivers=0)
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
    root_ids = {}       # root -> its CK_ID
    root_of_id = {}     # CK_ID -> the root its last root line names
    frame = None        # the open frame: [tick, state] with state 'frame', 'pass' or 'order'
    last_tick = None
    pass_ids = []       # CK_IDs of the open pass's records with in=-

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
            rid = int(parts[2][3:])
            root_ids[int(parts[1])] = rid
            root_of_id[rid] = int(parts[1])
        elif tag == "exec":
            cur = int(parts[1])
            cur_kind = "exec"
            cur_broken = False
            counts["execs"] += 1
            if cur in dropped:
                problem(lineno, "record of a dropped root")
            if parts[5] == "in=-" and frame and frame[1] == "pass":
                if parts[4] != "tick=%d" % frame[0]:
                    problem(lineno, "record of a pass with another tick than its frame's")
                pass_ids.append(root_ids.get(cur))
        elif tag in ("frame", "pass", "order", "endframe", "objects", "scripts", "flag", "objnext", "send", "deliver"):
            if cur is not None:
                problem(lineno, "%s line inside a record" % tag)
            if tag in ("frame", "flag", "objnext", "send", "deliver"):
                counts[{"frame": "frames", "flag": "flags", "send": "sends", "deliver": "delivers"}.get(tag, tag)] += 1
            if tag == "frame":
                tick = int(parts[1])
                if frame or (last_tick is not None and tick <= last_tick):
                    problem(lineno, "frame line before the last frame's endframe, or not after its tick")
                frame, last_tick = [tick, "frame"], tick
            elif tag == "pass":
                if not frame or frame[1] != "frame":
                    problem(lineno, "pass line not right after its frame line")
                else:
                    frame[1] = "pass"
                pass_ids = []
            elif tag == "order":
                if not frame or frame[1] != "pass":
                    problem(lineno, "order line outside a pass")
                else:
                    frame[1] = "order"
                order = [] if parts[1] == "-" else [int(v) for v in parts[1].split(",")]
                traced = [v for v in order if v in root_of_id and root_of_id[v] not in dropped]
                if traced != pass_ids:
                    problem(lineno, "order line is not the pass's records in order")
            elif tag == "endframe":
                if not frame or frame[1] != "order":
                    problem(lineno, "endframe without its order line")
                frame = None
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
