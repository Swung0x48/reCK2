import json, sys, collections, re
S=[]
for p in sys.argv[1:]: S += [s[1] for s in json.load(open(p))['samples']]
N=len(S)
def has(f, rx): return any(re.search(rx, x) for x in f)
groups=collections.Counter(); rest=[]
for f in S:
    if has(f, r'CKBehaviorManager::Execute'): groups['scripts']+=1
    elif has(f, r'CKIpionManager|IVP_|ivp_|PhysicsManager'): groups['physics']+=1
    else: groups['other']+=1; rest.append(f)
for k,v in groups.most_common(): print(f'{k:10s} {100*v/N:5.1f}%')
# for "other", attribute by the first frame (outermost->inner) matching a known bmmo/CK function list: print counts of frames appearing
inc=collections.Counter()
for f in rest:
    for x in set(f): inc[x]+=1
print('--- other: inclusive frames (share of all samples)')
for x,c in inc.most_common(70): print(f'{100*c/N:5.1f}%  {x[:110]}')
