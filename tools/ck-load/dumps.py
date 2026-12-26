"""Makes the dumps of ck_load for the game's files, and compares dumps (docs/spec/load-dump.md).

    python dumps.py make --tool <ck_load> --game <the game's folder> --out DIR [--map <file> ...] [--jobs 6]
    python dumps.py compare A B [--show 10]

make: base.cmo alone, every other file of the game on top of it in a run of its own, the maps given, the files the game
always loads together, and CASES. A run that fails is told and leaves no dump.
compare: two dumps, or two folders of them. The first object that differs is named with its first differing field, and
how many differ in all. Exit status 0: everything equal.

Dumps are made from the game's files: they stay out of the repository.
"""
import argparse
import subprocess
import sys
from concurrent.futures import ThreadPoolExecutor
from itertools import zip_longest
from pathlib import Path

ENTITIES = "3D Entities/"
BALLS, MENU, FIRST_LEVEL = ENTITIES + "Balls.nmo", ENTITIES + "Menu.nmo", ENTITIES + "Level/Level_01.NMO"
# What else can happen to script objects: the steps of main.cpp.
CASES = {
    "steps-old": ["base.cmo", "old"],
    "steps-old-values": ["base.cmo", "old-values", BALLS, "old-values"],
    "steps-frames": ["frames"],
    "steps-make": ["base.cmo", "make"],
    "steps-reset": ["base.cmo", MENU, "reset"],
    "steps-copy": ["base.cmo", BALLS, "copy"],
    "steps-unload": ["base.cmo", BALLS, "copy", "unload", FIRST_LEVEL],
    "steps-cut": ["base.cmo", "cut"],
    "steps-save": ["base.cmo", FIRST_LEVEL, "make", "save"],
}


def runs(game, maps):
    """{name of the dump: the words after OUT}"""
    files = sorted((p for p in (game / ENTITIES).rglob("*") if p.suffix.lower() == ".nmo"), key=lambda p: p.as_posix())
    names = {f.relative_to(game / ENTITIES).with_suffix("").as_posix().replace("/", "-"): f for f in files}
    names |= {f"map-{m.stem}": m.resolve() for m in maps}
    entities = [f.as_posix() for f in files if f.parent == game / ENTITIES]
    return ({"base": ["base.cmo"]} | {name: ["base.cmo", str(f)] for name, f in names.items()} | CASES
            | {"all-entities": ["base.cmo", *entities, FIRST_LEVEL, "sort"]})


def make(tool, game, out, maps, jobs):
    out.mkdir(parents=True, exist_ok=True)

    def one(item):
        name, words = item
        dump, log = out / f"{name}.txt", out / f"{name}.log"
        with log.open("wb") as f:
            status = subprocess.run([tool, game, dump, *words], stdout=f, stderr=f).returncode
        if status:
            dump.unlink(missing_ok=True)
        return name, status

    with ThreadPoolExecutor(jobs) as pool:
        results = list(pool.map(one, runs(game, maps).items()))
    failed = [r for r in results if r[1]]
    for name, status in failed:
        print(f"{name}: failed with {status & 0xffffffff:#x}, see {name}.log")
    print(f"{len(results) - len(failed)} of {len(results)} dumps in {out}")
    return bool(failed)


def records(dump):
    """{first line's first word: [the record's lines]}, in their order. A record starts at a line without indent."""
    found, now = {}, None
    for line in dump.read_text(encoding="ascii").splitlines():
        if not line.startswith(" "):
            key = line.split()[0]
            now = found.setdefault(line if key == "@callbacks" else key, [])
        now.append(line)
    if "@end" not in found:
        raise ValueError(f"{dump} is not whole")
    return found


def differences(a, b):
    """[(record, field, what A says, what B says)], one row for each record that differs: its first field."""
    rows = []
    # In A's order; what only B has comes last.
    for key in [*a, *(k for k in b if k not in a)]:
        x, y = a.get(key), b.get(key)
        if x == y:
            continue
        if x is None or y is None:
            rows.append(((x or y)[0], "", "there" if x else "not there", "there" if y else "not there"))
            continue
        one, two = next(p for p in zip_longest(x, y, fillvalue="  nothing more") if p[0] != p[1])
        rows.append((x[0], one.split(":")[0].strip() if one.startswith(" ") else "class or name", one.strip(), two.strip()))
    return rows


def report(a, b, show):
    """What differs between two dumps, as lines; none: nothing."""
    x = records(a)  # raises if A is not whole
    if a.read_bytes() == b.read_bytes():
        return []
    y = records(b)
    rows = differences(x, y)
    lines = [f"{len(rows)} of {len(x.keys() | y.keys())} records differ"]
    for record, field, says, other in rows[:show]:
        lines += [f"  {record}", f"    first at: {field or 'the record'}", f"      A  {says}", f"      B  {other}"]
    return lines


def compare(a, b, show):
    if a.is_dir():
        names = sorted({p.name for d in (a, b) for p in d.glob("*.txt")})
        pairs = [(a / n, b / n) for n in names]
    else:
        pairs = [(a, b)]
    equal = 0
    for one, two in pairs:
        if not (one.exists() and two.exists()):
            print(f"{one.name}: only in {(one if one.exists() else two).parent}")
            continue
        lines = report(one, two, show)
        equal += not lines
        if lines:
            print(f"{one.name}: " + "\n".join(lines))
    print(f"{equal} of {len(pairs)} dumps equal")
    return equal != len(pairs)


def main():
    p = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    commands = p.add_subparsers(dest="command", required=True)
    m = commands.add_parser("make")
    m.add_argument("--tool", type=Path, required=True)
    m.add_argument("--game", type=Path, required=True)
    m.add_argument("--out", type=Path, required=True)
    m.add_argument("--map", type=Path, action="append", default=[])
    m.add_argument("--jobs", type=int, default=6)
    c = commands.add_parser("compare")
    c.add_argument("a", type=Path)
    c.add_argument("b", type=Path)
    c.add_argument("--show", type=int, default=10)
    a = p.parse_args()
    if a.command == "make":
        return make(a.tool.resolve(), a.game.resolve(), a.out.resolve(), a.map, a.jobs)
    try:
        return compare(a.a, a.b, a.show)
    except ValueError as e:
        return e


if __name__ == "__main__":
    sys.exit(main())
