# -*- coding: utf-8 -*-
"""Summarise N0 census files (BMMO_DIAG_FRAMEDIFF output).  Usage: n0_summary.py <dir> [top]

One block per scene: root scripts grouped by name (time, executions, how many
state items an execution changes, how regular the change pattern is, writes from
outside between executions), prototypes by time, structural edits.
"""
import collections
import glob
import io
import os
import re
import sys

KINDS = ["块标志", "输入端口", "输出端口", "局部参数", "输出参数", "连线", "运算输出", "图簿记"]
EDITS = ["加子块", "删子块", "加连线", "删连线", "建端口", "删端口", "加参数", "删参数",
         "改参数来源", "改参数去向", "改连线端点", "换图/函数"]
TSC_PER_NS = 3.418


def kv(fields):
    out = {}
    for f in fields:
        if "=" in f:
            k, v = f.split("=", 1)
            out[k] = v
    return out


def ints(s):
    return [int(x) for x in s.split(",")] if s else []


def load(path):
    roots, protos, edits, ticks, extra = [], [], {}, [], {}
    with io.open(path, encoding="utf-8", errors="replace") as f:
        for line in f:
            p = line.rstrip("\n").split("\t")
            if p[0] == "root":
                d = kv(p[4:])
                sigs = []
                for s in d.get("sigs", "").split(";"):
                    if s:
                        h, n, c = s.split(":")
                        sigs.append((h, int(n), int(c)))
                roots.append(dict(id=int(p[1]), name=re.sub(r"\d{6,}", "#", p[2].strip()), owner=p[3],   # ids of players are not kept
                                   execs=int(d["execs"]), compared=int(d["compared"]),
                                  cycles=int(d["cycles"]), items=int(d["items"]), struct=int(d["struct"]),
                                  fexecs=int(d["foreign_execs"]), fitems=int(d["foreign_items"]), changed=int(d["changed"]),
                                  hist=ints(d["hist"]), kcount=ints(d["kcount"]), kchanged=ints(d["kchanged"]), kforeign=ints(d["kforeign"]),
                                  nsigs=int(d["nsigs"]), overflow=int(d["overflow"]), sigs=sigs))
            elif p[0] == "proto":
                d = kv(p[3:])
                protos.append(dict(guid=p[1], name=p[2], calls=int(d["calls"]), cycles=int(d["cycles"])))
            elif p[0] == "edits":
                d = kv(p[2:])
                edits[int(p[1])] = (int(d["total"]), int(d["in_behavior"]))
            elif p[0] == "edit_tick":
                ticks.append((int(p[1]), int(p[2])))
            elif len(p) == 2:
                extra[p[0]] = int(p[1])
    return roots, protos, edits, ticks, extra


def group(roots):
    g = collections.OrderedDict()
    for r in roots:
        a = g.setdefault(r["name"], dict(name=r["name"], n=0, execs=0, compared=0, cycles=0, items=0, changed=0, fexecs=0, fitems=0, struct=0,
                                         hist=[0] * 6, kchanged=[0] * 8, kforeign=[0] * 8, top1=0, top3=0, sigmax=0, overflow=0))
        a["n"] += 1
        for k in ("execs", "compared", "cycles", "changed", "fexecs", "fitems", "struct", "overflow"):
            a[k] += r[k]
        a["items"] += r["items"]
        for i in range(6):
            a["hist"][i] += r["hist"][i]
        for i in range(8):
            a["kchanged"][i] += r["kchanged"][i]
            a["kforeign"][i] += r["kforeign"][i]
        counts = sorted((s[1] for s in r["sigs"]), reverse=True)
        a["top1"] += sum(counts[:1])
        a["top3"] += sum(counts[:3])
        a["sigmax"] = max(a["sigmax"], r["nsigs"] + (1 if r["overflow"] else 0))
    return list(g.values())


def classify(a):
    c = a["compared"]
    if c < 20:
        return "一次性"
    if a["hist"][0] >= 0.95 * c:
        return "静止"
    if a["top3"] >= 0.95 * c and a["changed"] <= 8 * c:
        return "稳态"
    return "多变"


def pct(a, b):
    return "%.0f%%" % (100.0 * a / b) if b else "-"


def report(path, top):
    roots, protos, edits, ticks, extra = load(path)
    scene = os.path.basename(path).replace(".census.txt", "")
    groups = sorted(group(roots), key=lambda a: -a["cycles"])
    total = sum(a["cycles"] for a in groups)
    execs = sum(a["execs"] for a in groups)
    print("## %s" % scene)
    print()
    print("根脚本对象 %d 个，脚本名 %d 种，执行 %d 次，合计 %.1f ms（各根脚本耗时之和；被别的脚本同步调用的会算两次）。" %
          (len(roots), len(groups), execs, total / TSC_PER_NS / 1e6))
    print()
    by_class = collections.OrderedDict((k, [0, 0, 0]) for k in ("静止", "稳态", "多变", "一次性"))
    for a in groups:
        c = by_class[classify(a)]
        c[0] += 1
        c[1] += a["cycles"]
        c[2] += a["execs"]
    print("按类别：" + "；".join("%s %d 种，占耗时 %s、执行次数 %s" % (k, v[0], pct(v[1], total), pct(v[2], execs)) for k, v in by_class.items()))
    print()
    comp = sum(a["compared"] for a in groups)
    changed = sum(a["changed"] for a in groups)
    slots = sum(a["items"] // a["n"] * a["compared"] for a in groups)
    print("所有根脚本合计：平均每次执行改 %.2f 项，是它状态项的 %.2f%%。" % (changed / max(comp, 1), 100.0 * changed / max(slots, 1)))
    buckets = collections.OrderedDict((k, 0) for k in ("几乎不改（平均 < 0.05 项）", "平均 ≤ 4 项", "平均 ≤ 16 项", "平均 > 16 项"))
    pats = collections.OrderedDict((k, 0) for k in ("≤ 4 种", "5–24 种", "超过 24 种"))
    live = 0
    for a in groups:
        if a["compared"] < 20:
            continue
        live += a["cycles"]
        m = a["changed"] / a["compared"]
        buckets["几乎不改（平均 < 0.05 项）" if m < 0.05 else "平均 ≤ 4 项" if m <= 4 else "平均 ≤ 16 项" if m <= 16 else "平均 > 16 项"] += a["cycles"]
        pats["≤ 4 种" if a["sigmax"] <= 4 else "5–24 种" if a["sigmax"] <= 24 and not a["overflow"] else "超过 24 种"] += a["cycles"]
    print("常驻脚本（比较过 20 次以上）的耗时，按每次执行改多少项分：" + "；".join("%s %s" % (k, pct(v, live)) for k, v in buckets.items()) + "。")
    print("同样的耗时，按单个实例出现过多少种改动模式分：" + "；".join("%s %s" % (k, pct(v, live)) for k, v in pats.items()) + "。")
    print()
    print("| 脚本 | 实例 | 执行次数 | 占耗时 | 每次 ns | 状态项 | 0 改动 | 1–4 项 | 平均改动 | 前 3 种模式 | 模式数 | 外部改过 | 改的是什么 | 类别 |")
    print("|---|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---|---|")
    for a in groups[:top]:
        c = a["compared"]
        ktot = sum(a["kchanged"])
        kinds = "、".join("%s %s" % (KINDS[i], pct(a["kchanged"][i], ktot)) for i in sorted(range(8), key=lambda i: -a["kchanged"][i])[:3] if a["kchanged"][i]) or "-"
        print("| %s | %d | %d | %s | %.0f | %d | %s | %s | %.1f | %s | %s | %s | %s | %s |" % (
            a["name"], a["n"], a["execs"], pct(a["cycles"], total), a["cycles"] / TSC_PER_NS / max(a["execs"], 1), a["items"] // a["n"],
            pct(a["hist"][0], c), pct(a["hist"][1], c), a["changed"] / c if c else 0.0, pct(a["top3"], c),
            ("%d" % a["sigmax"]) + ("+" if a["overflow"] else ""), pct(a["fexecs"], c), kinds, classify(a)))
    print()
    ptotal = sum(p["cycles"] for p in protos)
    pcalls = sum(p["calls"] for p in protos)
    print("积木块原型 %d 种，调用 %d 次，合计 %.1f ms（含块内同步调用的脚本）。按耗时前 %d：" % (len(protos), pcalls, ptotal / TSC_PER_NS / 1e6, top))
    print()
    print("| 原型 | 调用次数 | 占调用 | 占耗时 | 每次 ns | 累计耗时 |")
    print("|---|---:|---:|---:|---:|---:|")
    acc = 0
    for p in sorted(protos, key=lambda p: -p["cycles"])[:top]:
        acc += p["cycles"]
        print("| %s | %d | %s | %s | %.0f | %s |" % (p["name"], p["calls"], pct(p["calls"], pcalls), pct(p["cycles"], ptotal),
                                               p["cycles"] / TSC_PER_NS / max(p["calls"], 1), pct(acc, ptotal)))
    print()
    print("按调用次数前 15：" + "、".join("%s %d" % (p["name"], p["calls"]) for p in sorted(protos, key=lambda p: -p["calls"])[:15]))
    print()
    et = sum(v[0] for v in edits.values())
    print("结构编辑 %d 次，发生在 %d 个 tick 里（%s）。" % (
        et, len(ticks), "tick " + "、".join(str(t[0]) for t in ticks[:12]) + (" …" if len(ticks) > 12 else "")))
    print("各类：" + "；".join("%s %d（脚本执行期间 %d）" % (EDITS[k], v[0], v[1]) for k, v in sorted(edits.items()) if v[0]))
    if extra.get("edit_ticks_dropped"):
        print("（另有 %d 次编辑的 tick 没记下）" % extra["edit_ticks_dropped"])
    print()


def main():
    d = sys.argv[1]
    top = int(sys.argv[2]) if len(sys.argv) > 2 else 30
    out = io.TextIOWrapper(sys.stdout.buffer, encoding="utf-8")
    sys.stdout = out
    for path in sorted(glob.glob(os.path.join(d, "*.census.txt"))):
        report(path, top)
    out.flush()


main()
