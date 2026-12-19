"""Summarize the timing matrix (medians of the runs)."""
import json, re, statistics, sys, pathlib

M = pathlib.Path(sys.argv[1] if len(sys.argv) > 1 else r"D:\repos\ck-engine-perf\matrix")
recs = ["SR01", "HS01", "HS12"]


def med(xs):
    xs = [x for x in xs if x is not None]
    return statistics.median(xs) if xs else None


def bal(kind, rec):
    loop, diag, fin = [], [], []
    for f in sorted(M.glob(f"{kind}_{rec}_*.err")):
        t = f.read_text(errors="replace")
        m = re.search(r"tas: (\S+) at frame (-?\d+); (\d+) frames played in ([\d.]+) s", t)
        if m:
            loop.append(float(m.group(4)) * 1000); fin.append((m.group(1), int(m.group(2))))
        d = re.search(r"diag: tick_ms=([\d.]+) process_ms=([\d.]+) behavior_ms=([\d.]+) managers_ms=([\d.]+) outside_process_ms=([\d.]+)", t)
        if d:
            diag.append(tuple(float(x) for x in d.groups()))
    return loop, diag, fin


def x86(rec):
    out = []
    for d in sorted(M.glob(f"x86_2002_{rec}_*")):
        if d.is_dir() and (d / "done.json").exists():
            j = json.loads((d / "done.json").read_text())
            out.append((j.get("run_seconds") * 1000, j.get("physics"), j.get("end_reason") or j.get("reason"), j.get("frames")))
    return out


def bt(kind, rec):
    out = []
    for f in sorted(M.glob(f"{kind}_{rec}_*.out")):
        try:
            j = json.loads(f.read_text())
        except Exception as e:
            out.append(("bad", str(e)[:60])); continue
        ph = {p["phase"]: p["total_ms"] for p in j.get("runtime_profile", {}).get("phases", [])}
        out.append({"host_ms": j.get("host_ms"), "finished": j.get("finished"), "frames": j.get("frames"),
                    "sr": j.get("sr_timer", {}).get("sr_api_ms"), "gameplay": ph.get("run_gameplay"),
                    "physics": ph.get("advance_physics")})
    return out


for rec in recs:
    print(f"== {rec}")
    loop, diag, fin = bal("bal_plain", rec)
    print(f"  Ballanced x64 x87-soft plain : loop {med(loop):9.1f} ms  runs={[round(x) for x in loop]}  {set(fin)}")
    loop2, diag2, fin2 = bal("bal_diag", rec)
    if diag2:
        cols = list(zip(*diag2))
        print(f"  Ballanced x64 x87-soft diag  : loop {med(loop2):9.1f} ms  tick {med(cols[0]):.1f}  process {med(cols[1]):.1f}"
              f"  scripts {med(cols[2]):.1f}  managers {med(cols[3]):.1f}  outside-process {med(cols[4]):.1f}")
    x = x86(rec)
    if x:
        print(f"  Ballanced x86 + 2002 physics : loop {med([a[0] for a in x]):9.1f} ms  runs={[round(a[0]) for a in x]}  {set((a[1], a[2], a[3]) for a in x)}")
    for kind in ["bt_native", "bt_virtools", "btprof_native", "btprof_virtools"]:
        r = [e for e in bt(kind, rec) if isinstance(e, dict)]
        if not r:
            continue
        line = f"  {kind:28s}: loop {med([e['host_ms'] for e in r]):9.1f} ms  finished={set(e['finished'] for e in r)} frames={set(e['frames'] for e in r)} sr={set(e['sr'] for e in r)}"
        if r[0]["gameplay"] is not None:
            line += f"  gameplay {med([e['gameplay'] for e in r]):.1f}  physics {med([e['physics'] for e in r]):.1f}"
        print(line)
