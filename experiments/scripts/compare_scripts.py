"""Headless vs headless, script by script: Ballanced x64 (SimTool --tas, CK's own per-root timers, scaled to the
unprofiled script-phase total) vs ballance-tas native (runtime-profile per-entry wall time), same TAS.
python compare_scripts.py TAG UNPROFILED_SCRIPT_MS   -> table + category sums (also written as compare_TAG.json)"""
import collections, json, re, sys

tag, unprof = sys.argv[1], float(sys.argv[2])

ours = collections.defaultdict(lambda: [0.0, 0, 0])
total = 0.0
for line in open(f'matrix/diagprof2_{tag}.err', encoding='utf-8', errors='replace'):
    m = re.match(r'diag-script:\s+([\d.]+) ms\s+(\d+) frames\s+(.*?) / (.*)$', line.rstrip())
    if m:
        a = ours[m.group(4).strip()]
        a[0] += float(m.group(1)); a[1] += int(m.group(2)); a[2] += 1
        total += float(m.group(1))
scale = unprof / total

theirs = collections.defaultdict(lambda: [0.0, 0, 0])
d = json.load(open(f'matrix/btprof_native_{tag}_1.out'))
for s in d['runtime_profile']['scripts']:
    a = theirs[s['name'].strip()]
    a[0] += s['total_ms']; a[1] += s['calls']; a[2] += 1

# First match wins.  "presentation" = sound, music, menu, sky, shadow, lightning, particles / animation frames.
CATS = [
    ('加载', r'^(Levelinit|Loading_|Delete_LoadID|.*_Init$|Gameplay_Refresh|Music_Init)'),
    ('玩法', r'_MF Script$'),
    ('声音/音乐', r'^(Sound_|Music_)'),
    ('菜单/界面', r'^(Menu_|Loading_Screen|Gameplay_Tutorial)'),
    ('天空/阴影/闪电', r'^(Gameplay_Sky|Ball_Shadow|Ball_LightningSphere|Gameplay_Blitz)'),
    ('粒子/动画帧', r'(Frame\d? script|Flame|Particle|Anim Script|BallParticle)'),
    ('玩法', r'.'),
]


def cat(name):
    for c, rx in CATS:
        if re.search(rx, name):
            return c


rows = []
for name in set(ours) | set(theirs):
    o, t = ours.get(name, [0, 0, 0]), theirs.get(name, [0, 0, 0])
    rows.append((cat(name), name, o[0] * scale, o[1], o[2], t[0], t[1], t[2]))
rows.sort(key=lambda r: -r[2])
print(f'{tag}: ours profiled {total:.1f} ms -> scaled to {unprof:.0f} ms (x{scale:.3f}); theirs scripts '
      f'{sum(r[5] for r in rows):.1f} ms')
print(f'{"category":10s} {"ours ms":>8s} {"frames":>7s} {"n":>3s} | {"tas ms":>7s} {"calls":>6s} {"n":>3s}  script')
for r in rows:
    if r[2] >= 1 or r[5] >= 0.5:
        print(f'{r[0]:10s} {r[2]:8.1f} {r[3]:7d} {r[4]:3d} | {r[5]:7.2f} {r[6]:6d} {r[7]:3d}  {r[1]}')
cats = collections.OrderedDict((c, [0.0, 0.0]) for c, _ in CATS)
for r in rows:
    cats[r[0]][0] += r[2]; cats[r[0]][1] += r[5]
print('-- by category (ms): ours / theirs')
for c, (o, t) in cats.items():
    print(f'  {c:10s} {o:8.1f} / {t:7.2f}')
json.dump({'tag': tag, 'categories': cats, 'rows': rows}, open(f'compare_{tag}.json', 'w', encoding='utf-8'),
          ensure_ascii=False, indent=1)
