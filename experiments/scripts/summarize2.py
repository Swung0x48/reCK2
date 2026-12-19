"""Scripts / physics / other for every configuration (medians).

Ballanced (both builds): scripts = TotalBehaviorExecution (activation pass + every script), physics = the physics
manager's Pre + PostProcess, other = the rest of CKContext::Process + the host's work around it.
ballance-tas: scripts = run_gameplay + apply_transitions, physics = advance_physics, other = the other phases + the
loop's remainder (host_ms - phases).
Retail: shares of the sampled runs (analyze_samples classes) applied to the median unsampled run_s.
"""
import collections, json, pathlib, re, statistics, sys
sys.path.insert(0, str(pathlib.Path(__file__).parent))
import analyze_samples as A

M1 = pathlib.Path(r"D:\repos\ck-engine-perf\matrix")
M2 = pathlib.Path(r"D:\repos\ck-engine-perf\matrix2")
med = lambda xs: statistics.median(xs) if xs else float('nan')
rows = []


def ck(text):
    d = re.search(r"ckdiag: frames=(\d+) process_ms=([\d.]+) behavior_ms=([\d.]+)", text)
    phys = re.findall(r"ckdiag-manager:\s+([\d.]+) ms\s+(TT Physics Manager|Physics Manager)", text)
    mgr = {m: float(v) for v, m in re.findall(r"ckdiag-manager:\s+([\d.]+) ms\s+(.+)", text)}
    return float(d.group(2)), float(d.group(3)), sum(float(v) for v, _ in phys), mgr


for rec in ["SR01", "HS01", "HS12"]:
    # Ballanced x64 x87-soft (SimTool --tas)
    tot, sc, ph = [], [], []
    for f in sorted(M2.glob(f"x64_{rec}_*.err")):
        t = f.read_text(errors="replace")
        loop = float(re.search(r"frames played in ([\d.]+) s", t).group(1)) * 1000
        proc, beh, phys, _ = ck(t)
        tot.append(loop); sc.append(beh); ph.append(phys)
    rows.append((rec, "Ballanced x64 + x87-soft physics", med(tot), med(sc), med(ph)))
    # Ballanced x86 + 2002 physics (studio host batch)
    tot, sc, ph = [], [], []
    for d in sorted(p for p in M2.glob(f"x86_{rec}_*") if p.is_dir()):
        j = json.loads((d / "done.json").read_text())
        t = (M2 / f"{d.name}.err").read_text(errors="replace")
        proc, beh, phys, _ = ck(t)
        tot.append(j["run_seconds"] * 1000); sc.append(beh); ph.append(phys)
    rows.append((rec, "Ballanced x86 + 2002 physics_RT", med(tot), med(sc), med(ph)))
    # retail original 2002
    runs = []
    for f in sorted(M2.glob(f"retail_{rec}_*.txt")):
        m = re.search(r"^run_s: ([\d.]+)", f.read_text(errors="replace"), re.M)
        if m:
            runs.append(float(m.group(1)) * 1000)
    shares = collections.Counter(); n = 0
    for f in sorted(M2.glob(f"retailS_{rec}_*.samples.jsonl")):
        txt = (M2 / f.name.replace(".samples.jsonl", ".txt")).read_text(errors="replace")
        run_s = float(re.search(r"^run_s: ([\d.]+)", txt, re.M).group(1))
        head, S = A.load(f)
        W = A.window(S, run_s)
        shares.update(A.cls(s) for s in W); n += len(W)
    if n:
        T = med(runs)
        sc = sum(v for k, v in shares.items() if k.startswith('scripts')) / n * T
        ph = shares['physics step'] / n * T
        rows.append((rec, "retail 2002 (Player + BML+ + mod)", T, sc, ph))
        detail = {k: round(100 * v / n, 1) for k, v in sorted(shares.items())}
        rows.append((rec, "  retail sample shares %", detail))
    # ballance-tas (first matrix)
    for kind, label in [("btprof_native", "ballance-tas native"), ("btprof_virtools", "ballance-tas Virtools interpreter")]:
        tot, sc, ph = [], [], []
        for f in sorted(M1.glob(f"{kind}_{rec}_*.out")):
            j = json.loads(f.read_text())
            p = {x["phase"]: x["total_ms"] for x in j["runtime_profile"]["phases"]}
            tot.append(j["host_ms"]); sc.append(p["run_gameplay"] + p["apply_transitions"]); ph.append(p["advance_physics"])
        plain = [json.loads(f.read_text())["host_ms"] for f in sorted(M1.glob(f"{kind.replace('btprof', 'bt')}_{rec}_*.out"))]
        rows.append((rec, label + " (profiled build)", med(tot), med(sc), med(ph)))
        rows.append((rec, "  " + label + " plain build loop", med(plain)))

for r in rows:
    if len(r) == 5:
        rec, label, T, sc, ph = r
        o = T - sc - ph
        print(f"{rec}  {label:38s} total {T:8.1f}  scripts {sc:8.1f} ({100*sc/T:4.1f}%)  physics {ph:8.1f} ({100*ph/T:4.1f}%)  other {o:8.1f} ({100*o/T:4.1f}%)")
    else:
        print(f"{r[0]}  {r[1]:38s} {r[2]}")
