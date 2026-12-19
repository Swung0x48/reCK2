"""Shares of a sampled retail run: python analyze_samples.py SAMPLES.jsonl RUN_S
Run window = the RUN_S seconds before the last sample whose call chain holds CKContext::Process.
The call chain holds the validated return addresses (the instruction before is a call), innermost first; BEH =
inside CKBehaviorManager::Execute / CKBeObject::ExecuteBehaviors / CKBehavior::Execute, PROC = inside
CKContext::Process."""
import collections, json, sys

SOUND = {'sounds.dll', 'dsound.dll', 'dx8soundmanager.dll'}
MOD = {'btstudioio.bmodp', 'bmlplus.dll', 'btstudioio_nofocus.dll'}


def load(path):
    lines = open(path).read().splitlines()
    return json.loads(lines[0]), [json.loads(l) for l in lines[1:]]


def mods(s):
    return {x.lower() for x in s['c']} | {s['m'].lower()}


def cls(s):
    m = mods(s)
    if 'beh' in m:
        if m & SOUND:
            return 'scripts: sound blocks'
        if 'tt_particlesystems_rt.dll' in m:
            return 'scripts: particle blocks'
        if 'physics_rt.dll' in m:
            return 'scripts: physics blocks'
        return 'scripts: other'
    if 'physics_rt.dll' in m:
        return 'physics step'
    if 'proc' in m:
        if m & SOUND:
            return 'Process: sound manager'
        if m & MOD:
            return 'Process: BML+ / mod'
        if 'dx5inputmanager.dll' in m:
            return 'Process: input manager'
        return 'Process: other'
    if m & MOD:
        return 'outside: BML+ / mod'
    return 'outside: other'


ORDER = ['scripts: other', 'scripts: sound blocks', 'scripts: particle blocks', 'scripts: physics blocks', 'physics step',
         'Process: sound manager', 'Process: BML+ / mod', 'Process: input manager', 'Process: other',
         'outside: BML+ / mod', 'outside: other']


def window(S, run_s):
    t_end = max(s['t'] for s in S if 'PROC' in s['c'])
    return [s for s in S if t_end - run_s <= s['t'] <= t_end]


if __name__ == '__main__':
    path, run_s = sys.argv[1], float(sys.argv[2])
    head, S = load(path)
    W = window(S, run_s)
    n = len(W)
    c = collections.Counter(cls(s) for s in W)
    print(f"{path}: {n} samples in the {run_s:.3f} s window ({n / run_s:.0f}/s)")
    for k in ORDER:
        if c[k]:
            sub = [s for s in W if cls(s) == k]
            top = collections.Counter(s['m'] for s in sub).most_common(3)
            print(f"  {k:26s} {100 * c[k] / n:5.1f} %  ~{run_s * c[k] / n * 1000:7.1f} ms   EIP: " +
                  ", ".join(f"{m} {100 * v / len(sub):.0f}%" for m, v in top))
