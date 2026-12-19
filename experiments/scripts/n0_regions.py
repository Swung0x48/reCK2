# -*- coding: utf-8 -*-
"""N0 second round: change patterns per top-level sub-graph ("region").  Usage: n0_regions.py <census dir> [top]

For every script name: patterns of the whole frame (per instance, capped at 24) against the patterns of its
regions taken one by one.  A script whose whole-frame patterns are many but whose regions each have few is
"many combinations of few local patterns" - the case a per-sub-graph resume point handles.
"""
import collections
import glob
import io
import os
import re
import sys

CAP = 24


def kv(fields):
    return dict(f.split("=", 1) for f in fields if "=" in f)


def load(path):
    roots = collections.OrderedDict()
    for line in io.open(path, encoding="utf-8", errors="replace"):
        p = line.rstrip("\n").split("\t")
        if p[0] == "root":
            d = kv(p[4:])
            roots[p[1]] = dict(name=re.sub(r"\d{6,}", "#", p[2].strip()), cycles=int(d["cycles"]), compared=int(d["compared"]),
                               nsigs=int(d["nsigs"]) + (1 if int(d["overflow"]) else 0), over=int(d["overflow"]) > 0, regions=[])
        elif p[0] == "region" and p[1] in roots:
            d = kv(p[5:])
            roots[p[1]]["regions"].append(dict(idx=int(p[3]), name=p[4], items=int(d["items"]), execs=int(d["changed_execs"]),
                                               changed=int(d["changed_items"]), nsigs=int(d["nsigs"]), over=int(d["overflow"]) > 0, top3=int(d["top3"])))
    return roots


def report(path, top, out):
    roots = load(path)
    scene = re.sub(r"_\d{14}", "", os.path.basename(path).replace(".census.txt", ""))
    g = collections.OrderedDict()
    for r in roots.values():
        a = g.setdefault(r["name"], dict(name=r["name"], n=0, cycles=0, compared=0, whole=0, whole_over=False, regs=0, live=0, maxreg=0, reg_over=0,
                                         exec_changed=0, exec_top3=0, worst=collections.Counter()))
        a["n"] += 1
        a["cycles"] += r["cycles"]
        a["compared"] += r["compared"]
        a["whole"] = max(a["whole"], r["nsigs"])
        a["whole_over"] |= r["over"]
        a["regs"] = max(a["regs"], len(r["regions"]))
        live = [x for x in r["regions"] if x["execs"]]
        a["live"] = max(a["live"], len(live))
        for x in live:
            n = x["nsigs"] + (1 if x["over"] else 0)
            a["maxreg"] = max(a["maxreg"], n)
            if x["over"]:
                a["reg_over"] += 1
                a["worst"][x["name"]] += 1
            a["exec_changed"] += x["execs"]
            a["exec_top3"] += x["top3"]
    groups = sorted(g.values(), key=lambda a: -a["cycles"])
    resident = [a for a in groups if a["compared"] >= 20 * a["n"]]
    total = sum(a["cycles"] for a in resident) or 1
    out.write("## %s\n\n" % scene)

    def share(pred):
        return "%.0f%%" % (100.0 * sum(a["cycles"] for a in resident if pred(a)) / total)

    out.write("常驻脚本的耗时，按整帧的改动模式数分：≤ 4 种 %s；5–24 种 %s；超过 24 种 %s。\n" % (
        share(lambda a: a["whole"] <= 4), share(lambda a: 4 < a["whole"] <= CAP and not a["whole_over"]), share(lambda a: a["whole_over"])))
    out.write("同样的耗时，按“模式最多的那个子图”的模式数分：≤ 4 种 %s；5–24 种 %s；超过 24 种 %s。\n\n" % (
        share(lambda a: a["maxreg"] <= 4 and not a["reg_over"]), share(lambda a: 4 < a["maxreg"] <= CAP and not a["reg_over"]), share(lambda a: a["reg_over"] > 0)))
    out.write("| 脚本 | 实例 | 占耗时 | 整帧模式 | 子图数 | 改过的子图 | 子图里最多 | 超过 24 种的子图 | 子图改动落在各自前 3 种模式里 |\n|---|---:|---:|---:|---:|---:|---:|---|---:|\n")
    for a in resident[:top]:
        worst = "、".join(n for n, _ in a["worst"].most_common(3)) or "-"
        out.write("| %s | %d | %.0f%% | %s | %d | %d | %s | %s | %s |\n" % (
            a["name"], a["n"], 100.0 * a["cycles"] / total, ("%d" % a["whole"]) if not a["whole_over"] else "24+", a["regs"], a["live"],
            ("%d" % a["maxreg"]) if not a["reg_over"] else "24+", worst,
            "%.0f%%" % (100.0 * a["exec_top3"] / a["exec_changed"]) if a["exec_changed"] else "-"))
    out.write("\n")


def main():
    d = sys.argv[1]
    top = int(sys.argv[2]) if len(sys.argv) > 2 else 16
    out = io.TextIOWrapper(sys.stdout.buffer, encoding="utf-8")
    for path in sorted(glob.glob(os.path.join(d, "*.census.txt"))):
        report(path, top, out)
    out.flush()


main()
