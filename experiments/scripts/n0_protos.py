# -*- coding: utf-8 -*-
"""N0: prototypes over all census files - coverage of calls and time, and which keep heap state in pointer locals.

Usage: n0_protos.py <census dir> <bb_protos.tsv> [top]
bb_protos.tsv: prototype name, 1 if its source declares a CKPGUID_POINTER / CKPGUID_VOIDBUF local, source file.
"""
import glob
import io
import os
import sys

TSC_PER_NS = 3.418


def main():
    d, table = sys.argv[1], sys.argv[2]
    top = int(sys.argv[3]) if len(sys.argv) > 3 else 40
    out = io.TextIOWrapper(sys.stdout.buffer, encoding="utf-8")
    ptr = {}
    for line in io.open(table, encoding="utf-8"):
        p = line.rstrip("\n").split("\t")
        ptr[p[0]] = p[1] == "1"
    protos = {}
    scenes = 0
    for path in sorted(glob.glob(os.path.join(d, "*.census.txt"))):
        scenes += 1
        for line in io.open(path, encoding="utf-8", errors="replace"):
            p = line.rstrip("\n").split("\t")
            if p[0] != "proto":
                continue
            calls = int(p[3].split("=")[1])
            cycles = int(p[4].split("=")[1])
            a = protos.setdefault(p[1], dict(name=p[2], calls=0, cycles=0, scenes=0))
            a["calls"] += calls
            a["cycles"] += cycles
            a["scenes"] += 1
    rows = sorted(protos.values(), key=lambda a: -a["cycles"])
    tc = sum(a["calls"] for a in rows)
    tt = sum(a["cycles"] for a in rows)
    out.write("%d 个场景合计：原型 %d 种，调用 %d 次，%.1f ms。\n\n" % (scenes, len(rows), tc, tt / TSC_PER_NS / 1e6))

    def cover(key, share):
        acc, n = 0, 0
        total = sum(a[key] for a in rows)
        for a in sorted(rows, key=lambda a: -a[key]):
            acc += a[key]
            n += 1
            if acc >= share * total:
                return n
        return n

    out.write("覆盖调用次数的 90%% 要 %d 种，99%% 要 %d 种；覆盖耗时的 90%% 要 %d 种，99%% 要 %d 种。\n\n" %
              (cover("calls", 0.9), cover("calls", 0.99), cover("cycles", 0.9), cover("cycles", 0.99)))
    unknown = [a for a in rows if a["name"] not in ptr]
    heap = [a for a in rows if ptr.get(a["name"])]
    out.write("在局部参数里放指针或原始缓冲区（堆上另有状态）的原型：%d 种，占调用 %.0f%%、耗时 %.0f%%。源码里找不到同名原型的：%d 种。\n\n" % (
        len(heap), 100.0 * sum(a["calls"] for a in heap) / tc, 100.0 * sum(a["cycles"] for a in heap) / tt, len(unknown)))
    out.write("| 原型 | 调用次数 | 占调用 | 占耗时 | 每次 ns | 累计耗时 | 堆上状态 |\n|---|---:|---:|---:|---:|---:|:---:|\n")
    acc = 0
    for a in rows[:top]:
        acc += a["cycles"]
        out.write("| %s | %d | %.1f%% | %.1f%% | %.0f | %.0f%% | %s |\n" % (
            a["name"], a["calls"], 100.0 * a["calls"] / tc, 100.0 * a["cycles"] / tt, a["cycles"] / TSC_PER_NS / max(a["calls"], 1),
            100.0 * acc / tt, "有" if ptr.get(a["name"]) else ("?" if a["name"] not in ptr else "")))
    out.write("\n堆上有状态的原型（按耗时）：" + "、".join("%s" % a["name"] for a in heap[:30]) + "\n")
    if unknown:
        out.write("\n源码里找不到同名原型的：" + "、".join(a["name"] for a in unknown[:30]) + "\n")
    out.flush()


main()
