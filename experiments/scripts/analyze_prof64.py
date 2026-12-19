"""Where the Ballanced script phase goes (sampler64 output). python analyze_prof64.py OUT1.json [OUT2.json ...]

Script phase = samples whose stack holds CKBehaviorManager::Execute. Inside it:
- in a BB: the stack holds CKBehavior::ExecuteFunction; the BB is the frame it called (innermost-first stacks);
- machinery: the rest of the script phase (graph walk, activation pass, link propagation).
Top frames are grouped by category (rules below, first match wins)."""
import collections, json, re, sys

CATS = [
    ('parameter access', r'CKParameter(In|Out|Local|Operation|Manager)?::|::GetInputParameter|::GetOutputParameter|::GetLocalParameter|'
                         r'::SetOutputParameter|::SetLocalParameter|ParameterValue|ParamOp|^CK\w*Op\w*\(|DoOperation|GetRealSource|DataChanged|CopyValue'),
    ('graph scheduling', r'CKBehavior::(Execute|FindNextBehaviorsToExecute|CheckIOsActivation|CheckBehaviorActivity|ActivateInput|ActivateOutput|'
                         r'IsInputActive|IsOutputActive|ExecuteFunction|GetInput|GetOutput|IsActive|Activate|GetFlags)|CKBehaviorIO::|CKBehaviorLink::|'
                         r'CKBehaviorManager::|CKBeObject::ExecuteBehaviors|CKBehavior::\w+'),
    ('object lookup / ids', r'CKContext::GetObject|CKObjectManager::|XHashTable|XSHashTable|GetObjectByName|CKContext::GetObjectsList|CKGroup::|CKDataArray::'),
    ('memory / strings', r'malloc|free|operator new|operator delete|memcpy|memmove|memset|strcmp|strlen|_stricmp|XString|Rtl\w*Heap|strcpy'),
    ('3D / math', r'CK3dEntity::|CK3dObject::|CKMesh::|Vx|VxMatrix|VxVector|VxQuaternion|Vx3D|RCK3dEntity|CKRenderObject::'),
    ('messages', r'CKMessage'),
]


def cat(name):
    for c, rx in CATS:
        if re.search(rx, name):
            return c
    return 'other'


samples = []
for p in sys.argv[1:]:
    samples += [s[1] for s in json.load(open(p))['samples']]
N = len(samples)
script = [f for f in samples if any('CKBehaviorManager::Execute' in x for x in f)]
phys = [f for f in samples if f not in script and any(re.search(r'CKIpionManager|IVP_|ivp_|PhysicsManager', x) for x in f)]
print(f'{N} samples; script phase {len(script)} ({100*len(script)/N:.1f}%), physics {len(phys)} ({100*len(phys)/N:.1f}%)')

inbb, mach = [], []
bb_incl = collections.Counter()
for f in script:
    idx = next((i for i, x in enumerate(f) if x.startswith('CKBehavior::ExecuteFunction')), None)
    if idx is not None and idx > 0:
        inbb.append(f); bb_incl[f[idx - 1]] += 1
    else:
        mach.append(f)
S = len(script)
print(f'\nscript phase: inside BB functions {len(inbb)} ({100*len(inbb)/S:.1f}%), CK machinery outside BBs {len(mach)} ({100*len(mach)/S:.1f}%)')

for title, group in [('whole script phase', script), ('machinery outside BBs', mach), ('inside BB functions', inbb)]:
    c = collections.Counter(cat(f[0]) for f in group)
    print(f'\n[{title}] top frame by category:')
    for k, v in c.most_common():
        print(f'   {k:22s} {100*v/len(group):5.1f}% of this group  ({100*v/S:5.1f}% of the script phase)')

print('\nBB functions, inclusive (share of the script phase):')
for k, v in bb_incl.most_common(25):
    print(f'   {100*v/S:5.1f}%  {k}')

print('\ntop frames (exclusive) in the script phase:')
for k, v in collections.Counter(f[0] for f in script).most_common(30):
    print(f'   {100*v/S:5.1f}%  {k}')

# where parameter access is called from
pa = [f for f in script if cat(f[0]) == 'parameter access']
callers = collections.Counter()
for f in pa:
    nxt = next((x for x in f[1:] if cat(x) != 'parameter access'), '?')
    callers[nxt] += 1
print('\nparameter access: first non-parameter caller:')
for k, v in callers.most_common(15):
    print(f'   {100*v/S:5.1f}%  {k}')
