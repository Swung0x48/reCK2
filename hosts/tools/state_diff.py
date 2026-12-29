"""Are two runs' engine states the same, apart from a written list?

    BallanceMMOSimTool --studio-host --batch ... --snapshots 10000 --ss-cold 1 --ss-export DIR      (one run each)
    python state_diff.py REF NEW --again REF2 --except state_exceptions.txt [MORE.txt ..]

REF, NEW and REF2 are such folders, written by one executable; REF2 is a second run with REF's arguments. A place where
REF and REF2 already differ (addresses, bytes never set) says nothing and is left out. Every other difference is
printed as `part.field  object  (in how many states)`; those the list names are counted apart, with the list's line
they fall under. The check for unseen particles also requires the exact aging policy in each run, before any
run-to-run differences can be filtered. An object goes by its id and the name it had at that state: ids are
used again when a level is started again or left. Exit 0: nothing outside the list."""
import argparse, collections, re, struct, sys
from pathlib import Path

PARTS = '''time tt_time behaviours links parameters beobjects messages behaviour_manager scenes arrays entities render 2d extra
shadow particles input sound groups attributes heap_parameters opaque 2d_derived materials lights cameras textures scene_env
meshes sky callbacks render_env dependencies objects allocator'''.split()
# Moveable flags that say which of an entity's derived values (inverse matrix, boxes, screen extents) were worked out
# since it moved, whose box was set by hand (particle blocks do), and that it moved in this frame.
DERIVED = 0x00400000 | 0x00004000 | 0x00000020 | 0x00020000 | 0x00000010 | 0x00000004 | 0x40000000
BLOCK_PARTS = ('handle_blocks', 'listeners', 'contacts')   # of the physics, by block
PICTURE = ('materials', 'lights', 'cameras', 'textures', 'scene_env', 'meshes')


class Reader:
    def __init__(self, data): self.data, self.at = data, 0
    def take(self, n):
        self.at += n
        if self.at > len(self.data): raise ValueError('the state does not parse')
        return self.data[self.at - n:self.at]
    def num(self, fmt='I'): return struct.unpack('<' + fmt, self.take(struct.calcsize('<' + fmt)))[0]
    def blob(self, size='I'): return self.take(self.num(size))
    def ids(self, n=None):                                 # -1 = no list
        n = self.num('i') if n is None else n
        return struct.unpack(f'<{n}I', self.take(4 * n)) if n != -1 else None
    def more(self): return self.at < len(self.data)


def read_state(path, sizes):
    r = Reader(path.read_bytes())
    r.blob('Q')                                            # build id
    r.take(8)
    s = {'baseline': r.take(8), 'frame': r.take(8), 'host': r.blob('Q'), 'object_count': r.take(4), 'object_diff': r.blob('Q')}
    s.update({p: r.blob('Q') for p in PARTS})
    s['picture'] = b''.join(s.pop(p) for p in PICTURE)
    s['unrestorable'] = r.blob('Q')
    s['new_names'] = b''.join(r.take(4) + r.blob('Q') for _ in range(r.num('Q')))
    s['initial_conditions'] = r.take(8)
    for p in ('physics', 'physics_queue'): s[p] = r.blob('Q')
    s['bodies'] = b'\0'.join(r.blob('Q') for _ in range(r.num('Q')))
    for p in ('forces', 'joints', 'handle_blocks'): s[p] = r.blob('Q')
    s['lifetimes'] = b''.join(r.blob('Q') + r.take(8) for _ in range(r.num('Q')))
    for p in ('listeners', 'contacts', 'springs', 'contact_records'): s[p] = r.blob('Q')
    s['surfaces'] = b''.join(r.blob('Q') + r.take(17) for _ in range(r.num('Q')))
    s['physics_globals'], s['x87'], s['rand'], s['ticks'] = r.take(sizes[0]), r.take(sizes[1]), r.take(4), r.take(8)
    s['births'] = r.data[r.at:]
    del s['object_diff']                                   # the part `objects` has the same
    s['forces'] = b''.join(s['forces'][k:k + 4] + s['forces'][k + 8:k + 64] for k in range(0, len(s['forces']), 64))   # 4 of 64 unused
    return s


def emitter_mode(emitter, unseen, owner):
    """The 64-bit emitter word holds a short draw count and two independent flags."""
    interactors, deflectors = struct.unpack_from('<II', emitter, 252)
    draws, age, few_inputs = struct.unpack_from('<hBB', emitter, 328)
    # ConfigureStorage caches the manager's policy only for independent emitters.
    expected = int(unseen and not interactors and not deflectors)
    if age != expected:
        raise ValueError(f'{owner}: m_AgeOnly is {age}, expected {expected}')
    return draws, few_inputs


def fields(part, data, run=None):
    """One part as {(object id or 0, field): value}; a part without a decoder is words of 4 bytes."""
    r, out = Reader(data), {}
    def callbacks(owner):
        if not r.num('B'): return
        for when in ('pre', 'post'):
            for _ in range(r.num('i')):
                code, argument, temporary = r.take(8), r.take(8), r.take(4)
                out[owner, f'{when} callback {code.hex()} {argument.hex()}'] = temporary
        if r.num('B'): out[owner, 'callback'] = r.take(16)
    def node(owner):
        if not r.num('B'): return
        out[owner, 'node flags'], out[owner, 'node index'], out[owner, 'node box'] = r.take(4), r.take(4), r.take(24)
        out[owner, 'node'] = r.take(20)                    # priorities, masks, children to parse, parent
        out[owner, 'node children'] = r.ids()
    if part == 'behaviours':
        for _ in range(r.num('i')):
            i = r.num()
            out[i, 'flags'], out[i, 'last time'], out[i, 'inputs'], out[i, 'outputs'], out[i, 'delayed links'] = (
                r.take(4), r.take(4), r.ids(), r.ids(), r.ids())
    elif part == 'behaviour_manager':                      # the objects whose scripts run, in this order; the blocks
        for name in ('objects', 'blocks'):
            out[0, f'order of {name}'] = ids = r.ids()
            for i in ids: out[i, f'in {name}'] = True
        for _ in range(r.num('i')):
            i = r.num()
            out[i, 'next frame'] = r.take(4)
    elif part == 'objects':                                # those made or changed since the first state: flags, class
        out[0, 'count'] = r.take(4)
        while r.more():
            i = r.num()
            out[i, 'flags and class'] = r.take(8)
    elif part == 'scenes':
        for _ in range(r.num('i')):
            i = r.num()
            for _ in range(r.num('i')):
                o = r.num()
                out[o, f'flags in scene {i}'] = r.take(4)
    elif part == 'links':
        for _ in range(r.num('i')):
            i = r.num()
            out[i, 'delay'] = r.take(8)
    elif part in ('parameters', 'heap_parameters'):
        while r.more():
            i = r.num()
            out[i, 'value'] = r.blob()
    elif part == 'picture':                                # what the first state had, then the records changed since
        out = {(i, 'record'): v for i, v in run.picture.items()}
        while r.more():
            i = r.num()
            out[i, 'record'] = r.blob()
        for i in run.meshes & {i for i, _ in out}:         # RCKMesh::m_DrawFlags: behind 6 counts, the channels, 48 bytes
            record = out[i, 'record']
            at = 76 + 8 * struct.unpack('<i', record[24:28])[0]
            out[i, 'record'], out[i, 'draw flags'] = record[:at] + record[at + 4:], record[at:at + 4]
    elif part == 'arrays':
        for _ in range(r.num('i')):
            i, columns, rows = r.num(), r.num('i'), r.num('i')
            types = r.ids(columns)
            out[i, 'rows'] = rows
            for row in range(rows):
                for c, t in enumerate(types):              # 3 = string, 5 = parameter (CK_ARRAYTYPE)
                    out[i, f'cell {row},{c}'] = (r.take(1) + r.blob() if t == 3 else
                                                 (r.blob() if r.num() else b'') if t == 5 else r.take(4))
    elif part == 'entities':
        for _ in range(r.num('i')):
            i = r.num()
            out[i, 'parent'], out[i, 'children'] = r.take(4), r.ids()
            for name, size in (('local matrix', 64), ('world matrix', 64), ('inverse matrix', 64), ('moveable flags', 4), ('entity flags', 4),
                               ('local box', 24), ('world box', 24), ('hierarchical box', 24), ('render extents', 16), ('mesh', 4)):
                out[i, name] = r.take(size)
            flags, = struct.unpack('<I', out[i, 'moveable flags'])
            out[i, 'moveable flags'], out[i, 'up to date'] = flags & ~DERIVED, flags & DERIVED
            node(i)
    elif part == '2d':
        for _ in range(r.num('i')):
            i = r.num()
            out[i, 'parent'], out[i, 'material'], out[i, 'children'] = r.take(4), r.take(4), r.ids()
            out[i, 'rect'], out[i, 'source rect'], out[i, 'flags'], out[i, 'z order'] = r.take(16), r.take(16), r.take(4), r.take(4)
            if r.num('B'): out[i, 'homogeneous rect'] = r.take(16)
    elif part == '2d_derived':
        while r.more():
            i = r.num()
            out[i, 'rects'] = r.take(32)
    elif part == 'render' and r.num('B'):
        for k, i in enumerate(r.ids()): out[i, 'moved'] = True
        out[0, 'entities'] = r.ids()
        node(0)
        out[0, 'rest'] = r.data[r.at:]
    elif part == 'particles':
        while r.more():
            i, e = r.num(), Reader(r.blob())
            if not e.data: continue
            emitter, pool = e.blob(), e.num('i')
            for k in range(0, len(emitter), 4): out[i, f'emitter +{k}'] = emitter[k:k + 4]
            if run and run.unseen is not None:
                out[i, 'emitter +328'] = emitter_mode(emitter, run.unseen, f'{run.path}, frame {run.frame}, emitter {i}')
            if pool < -1:                                  # --unwatched draws: the lives and nothing else
                rest = e.data[e.at:]
                out[i, 'lives'] = sorted(rest[k:k + 4] for k in range(0, len(rest), 4))
                continue
            each = (len(e.data) - e.at) // pool if pool > 0 else 0
            impacts = Reader(e.data[-4:]).num('i') if pool > 0 else 0
            each = (len(e.data) - e.at - 12) // pool if pool > 0 and not impacts else each
            life, after = [], []
            for k in range(max(pool, 0)):                  # Particle::m_Life at 64; the last word is the next in its list
                p = e.take(each)
                life.append(p[64:68]); after.append(struct.unpack('<i', p[-4:])[0])
                out[i, f'particle {k}'] = p[:64] + p[68:-8]
            for name in ('alive', 'free'):
                k, chain = e.num('i'), []
                while k >= 0: chain.append((k, life[k]) if name == 'alive' else k); k = after[k]
                out[i, name] = chain
            out[i, 'lives'] = sorted(value for _, value in out[i, 'alive'])
            out[i, 'impacts'] = e.data[e.at:]
    elif part == 'sound':
        count = r.num('i')
        for _ in range(count):
            i = r.num()
            out[i, 'sound'], out[i, 'final gain'], out[i, 'times'] = r.take(44), r.take(4), r.take(36)
            out[i, 'source'] = r.take(16)                  # exists, type, position, playing
            out[i, 'gain'], out[i, 'eq'], out[i, 'pitch'] = r.take(4), r.take(4), r.take(4)
            out[i, 'priority'], out[i, 'pan'], out[i, 'place'] = r.take(4), r.take(4), r.take(12)
        out[0, 'instances'] = r.data[r.at:]
    elif part == 'callbacks':
        while r.more():
            i, inner = r.num(), r.blob()
            r2, r = r, Reader(inner)
            while r.more(): callbacks(i)
            r = r2
    elif part == 'render_env':
        while r.more():
            i = r.num()
            out[i, 'light, fog, camera'] = r.take(28)
            if r.num('B'):
                for _ in range(3): callbacks(i)
    elif part == 'messages':                               # per type the blocks that wait, in order; what came this frame
        for t in range(r.num('i')):
            waiting = [(r.num(), r.num(), r.num()) for _ in range(r.num('i'))]
            out[0, f'order of type {t}'] = [block for _, block, _ in waiting]
            for owner, block, output in waiting: out[block, f'waits for type {t}'] = owner, output
        out[0, 'this frame'] = r.data[r.at:]
    elif part == 'opaque':
        while r.more():
            i, kind, values = r.num(), r.take(1), []
            while (k := r.num('i')) != -1: values.append((k, r.blob()))
            out[i, 'set'] = kind, values
    elif part == 'handle_blocks': out = {(i, 'has a handle'): True for i in r.ids(len(data) // 4)}
    elif part in ('listeners', 'contacts'):
        while r.more():
            i = r.num()
            out[i, 'on'], out[i, 'values'] = r.take(4), r.take({'listeners': 36, 'contacts': 272}[part])
    else: out = words(data)
    return out


def words(data):
    out = {(0, f'byte {k}'): data[k:k + 4] for k in range(0, len(data), 4)}
    out[0, 'size'] = len(data)
    return out


def diff(a, b, runs):
    """{(part, id, field, object)} that differ between two states of two runs, both read up to that state."""
    found = {}
    names = [run.names for run in runs]
    for i in names[0].keys() | names[1].keys():
        if names[0].get(i) != names[1].get(i): found['names', i, 'name', names[0].get(i) or names[1][i]] = tuple(n.get(i) for n in names)
    for part in a:
        # A missing tier change can leave identical emitter bytes. Check both runs even then.
        if part == 'picture' or (part == 'particles' and runs[0].unseen is not None):
            x, y = (fields(part, s[part], run) for s, run in zip((a, b), runs))
        elif a[part] == b[part]: continue
        elif part in (*PARTS, *BLOCK_PARTS): x, y = fields(part, a[part]), fields(part, b[part])
        else: x, y = words(a[part]), words(b[part])
        for name in [name for i, name in x if not i and name.startswith('order of')]:   # of what both have: membership is a value per object
            if (0, name) in y: x[0, name], y[0, name] = ([i for i in s[0, name] if i in t[0, name]] for s, t in ((x, y), (y, x)))
        for key in x.keys() | y.keys():
            if x.get(key) != y.get(key):
                who = names[0].get(key[0]) or names[1].get(key[0]) or f'gone (id {key[0]})' if key[0] else ''
                found[(part, *key, who)] = (x.get(key), y.get(key))
    return found


class Run:
    """A folder of states. `names` are the objects' paths at the state read last (read them in order)."""
    def __init__(self, path, unseen=None):
        self.unseen = unseen
        self.path, self.names, self.picture = path, {}, {}
        head, *states = (path / 'names.txt').read_text(encoding='latin-1').split('\nstate ')
        self.sizes = tuple(map(int, head.split()[1:]))
        self.changes = collections.defaultdict(list)
        for at, *lines in (s.rstrip('\n').split('\n') for s in states): self.changes[int(at)] += lines   # a frame can have two
        r = Reader((path / 'first_picture.bin').read_bytes())
        while r.more():
            i = r.num()
            self.picture[i] = r.blob('Q')

    def read(self, frame):
        self.frame = frame
        later = bool(self.names)
        for line in self.changes[frame]:
            i, name = line.split('\t', 1)
            if later: self.picture.pop(int(i), None)       # gone, or its id is another object's now
            if name: self.names[int(i)] = name
            else: del self.names[int(i)]
        self.meshes = {i for i, name in self.names.items() if name.startswith('Mesh ')}
        return read_state(self.path / f'state_{frame}.snap', self.sizes)


def main():
    a = argparse.ArgumentParser()
    a.add_argument('ref', type=Path); a.add_argument('new', type=Path)
    a.add_argument('--again', type=Path); a.add_argument('--except', dest='exceptions', type=Path, nargs='+', default=[])
    a.add_argument('--values', action='store_true', help='print the first two values of each difference')
    a = a.parse_args()
    rules = []
    check_aging = False
    for line in (line for file in a.exceptions for line in file.read_text(encoding='utf-8').splitlines()):
        if line.strip() and not line.startswith('#'):
            if line.strip() == 'check particle aging':
                check_aging = True
                continue
            place, who = re.split(r'\s{2,}', line.strip())[:2]
            rules.append((re.compile(place), re.compile(who), line.strip()))
    ref = Run(a.ref, False if check_aging else None)
    new = Run(a.new, True if check_aging else None)
    again = Run(a.again, ref.unseen) if a.again else None
    states = sorted(ref.changes)
    if not states or any(sorted(r.changes) != states for r in (new, again) if r):
        print('the runs have different states'); return 2
    noise, found = set(), collections.defaultdict(list)
    for frame in states:
        state = ref.read(frame)
        if again: noise |= diff(state, again.read(frame), (ref, again)).keys()
        for key, values in diff(state, new.read(frame), (ref, new)).items(): found[key].append((frame, values))
    for key in noise: found.pop(key, None)
    listed, open_ = collections.Counter(), collections.Counter()
    sample = {}
    for (part, i, field, who), where in found.items():
        place = f'{part}.{field}'
        rule = next((line for p, w, line in rules if p.fullmatch(place) and w.search(who)), None)
        if rule: listed[rule] += 1
        else: open_[re.sub(r'\d+,', '#,', place), who] += len(where); sample[re.sub(r'\d+,', '#,', place), who] = where[0]
    print(f'{len(states)} states, {len(noise)} places differ between two runs of the reference, '
          f'{sum(listed.values())} listed, {len(open_)} NOT LISTED')
    for place, n in sorted(collections.Counter(re.sub(r'\d+', '#', f'{part}.{field}') for part, _, field, _ in noise).items()):
        some = sorted({who for part, _, field, who in noise if re.sub(r'\d+', '#', f'{part}.{field}') == place})[:4]
        print(f'  noise {n:6d}  {place}  ', '; '.join(x[:60] for x in some))
    for (place, who), n in sorted(open_.items()):
        print(f'  {place:32s} {who[:170]}  ({n})')
        if a.values:
            state, (x, y) = sample[place, who]
            at = next((i for i, (p, q) in enumerate(zip(x, y)) if p != q), 0) if isinstance(x, bytes) and isinstance(y, bytes) else 0
            print(f'      frame {state}, from byte {at}', *(v[at:at + 24].hex() if isinstance(v, bytes) else str(v)[:120] for v in (x, y)), sep='\n        ')
    for line, n in listed.items(): print(f'  listed {n:6d}  {line}')
    return 1 if open_ else 0


if __name__ == '__main__':
    sys.stdout.reconfigure(encoding='utf-8')
    try:
        sys.exit(main())
    except ValueError as error:
        sys.exit(str(error))
