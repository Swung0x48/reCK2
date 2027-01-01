"""Do two runs of a TAS have the same result? For a host that needs nothing (--needs replay, hosts/README.md).
  python replay_diff.py REFERENCE NEW        two output folders of the player, or two folders of such folders
The result: the ball at every tick, what pushed and touched it, sector, points, lives, the clocks; every event with its
frame; the level's objects; how and when the run ended, with its time. All of that is compared byte for byte. NOT_RESULT
is the whole list of what is not. Exit status 0: all the same; 1: not; 2: nothing to compare."""
import json, struct, sys
from pathlib import Path

HEADER = struct.Struct('<8sIIIIQ')   # trace.bin: BTSTRACE, 1, version of the record, its size, 0, how many
VERSION, SIZE = 3, 696               # proto/bts_proto.h, bts_trace_record
FIELDS = [   # name, struct format; the record in its order
    ('frame', 'q'), ('delta_ms', 'f'), ('keys', 'I'), ('game_time_ms', 'd'), ('sr_ms', 'd'), ('ivp_time', 'd'), ('psi_count', 'I'),
    ('psis_this_frame', 'H'), ('flags', 'H'), ('ball_type', 'B'), ('contact_count', 'B'), ('contact_total', 'B'), ('followers', 'B'),
    ('sector', 'i'), ('points', 'i'), ('lives', 'i'), ('life_bonus', 'i'), ('ball_name', 'I'), ('ball_matrix', '12f'), ('ivp_pos', '3d'),
    ('ivp_quat', '4d'), ('velocity', '3f'), ('angular_velocity', '3f'), ('camera_pos', '3f'), ('camera_dir', '3f'), ('camera_yaw', 'f'),
    ('reserved1', 'f'), ('contacts', '160s'), ('push_keys', '3f'), ('push_other', '3f'), ('inv_mass', 'f'), ('damp_scale', 'f'),
    ('gravity', '3f'), ('psi_dt', 'f'), ('pieces', '256s')]
NOT_RESULT = {   # field of the record: why it may differ
    'camera_pos': 'where the picture is taken from; keys push along camera_yaw, which is compared',
    'camera_dir': 'the same: from the camera to the point it looks at'}
WALL_TIMES = ('boot_seconds', 'run_seconds', 'load_seconds', 'reset_seconds', 'host_seconds', 'frames_per_second')   # of done.json
PROGRAM = ('allocator',)   # of done.json: what the program is made of

PLACES, at = {}, 0
for name, form in FIELDS:
    PLACES[name] = slice(at, at + struct.calcsize('<' + form)); at = PLACES[name].stop
assert at == SIZE


def records(path):
    data = path.read_bytes(); magic, _, version, size, _, count = HEADER.unpack_from(data)
    if (magic, version, size) != (b'BTSTRACE', VERSION, SIZE) or len(data) != HEADER.size + count * SIZE:
        raise ValueError(f'{path}: not a trace of version {VERSION} with records of {SIZE} bytes')
    return data[HEADER.size:], count


def trace(a, b):
    """{field: [ticks that differ, the first one, its two values]}, or a text when the lengths differ"""
    (x, n), (y, m) = records(a), records(b)
    if n != m: return f'{n} ticks / {m} ticks'
    found = {}
    for i in range(n):
        p, q = x[i * SIZE:(i + 1) * SIZE], y[i * SIZE:(i + 1) * SIZE]
        if p == q: continue
        for name, form in FIELDS:
            s = PLACES[name]
            if p[s] != q[s]: found.setdefault(name, [0, i, struct.unpack('<' + form, p[s]), struct.unpack('<' + form, q[s])])[0] += 1
    return found


def without_old_switches(done):
    """A record made when the score ball's arithmetic was a switch, with it on, says the same as one made without the switch."""
    quirks = done.get('quirks')
    if isinstance(quirks, dict) and quirks.get('extra_x87') is True:
        done['quirks'] = {k: v for k, v in quirks.items() if k != 'extra_x87'}
    return done


def differences(a, b):
    """what differs in the result of run b, lines; and in what is no result, {field: ticks}"""
    t = trace(a / 'trace.bin', b / 'trace.bin')
    if isinstance(t, str): return ['trace.bin: ' + t], {}
    out = [f'trace.bin {name}: {n} ticks, first {i}: {p} / {q}'[:300] for name, (n, i, p, q) in t.items() if name not in NOT_RESULT]
    for f in ('events.bin', 'level.bin', 'trace.txt'):
        x, y = (p.read_bytes() if p.exists() else None for p in (a / f, b / f))
        if x is None and f != 'trace.txt': out.append(f'{f}: the reference has none')   # trace.txt: only with an option of its own
        elif x is not None and x != y: out.append(f'{f}: differs' if y is not None else f'{f}: missing')
    p, q = (without_old_switches(json.loads((d / 'done.json').read_text())) for d in (a, b))
    out += [f'done.json {k}: {p.get(k)} / {q.get(k)}' for k in sorted(p | q) if k not in WALL_TIMES + PROGRAM and p.get(k) != q.get(k)]
    return out, {name: v[0] for name, v in t.items() if name in NOT_RESULT}


def main():
    a, b = map(Path, sys.argv[1:3])
    runs = [''] if (a / 'done.json').exists() else sorted(d.name for d in a.iterdir() if (d / 'done.json').exists())
    if not runs: print('nothing to compare in', a); return 2
    bad = 0; ticks = 0
    for run in runs:
        try: out, rest = differences(a / run, b / run)
        except (OSError, ValueError) as e: out, rest = [str(e)], {}
        bad += bool(out)
        for line in out: print(f'{run or b}: {line}')
        ticks += (a / run / 'trace.bin').stat().st_size // SIZE
    print(f'{len(runs)} runs, {ticks} ticks: ' + (f'{bad} with another result' if bad else 'the same result'))
    return 1 if bad else 0


if __name__ == '__main__':
    sys.exit(main())
