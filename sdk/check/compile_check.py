"""Compiles, for syntax only, every unit of a build that sees the CK2 headers, against another CK2 include folder.

    compile_check.py --database build/compile_commands.json --from <CK2 include folder of that build> --to <SDK folder>
                     --log out.log [--known known.tsv] [--only TEXT] [--compiler clang++] [--jobs 4]

The database names every unit with its own options; only the include folder is exchanged.
known.tsv (path end, kind, reason) names what is not expected to compile, with why:
  leaves  the unit is not part of the new build (left out here)
  later   this file, a unit or a header, takes a field and is changed in a later step; a row no error lies in is stale
  theirs  an error in this file has nothing to do with the folder: some compiler refuses it with the build's own as well
A unit is known to fail if every one of its errors lies in a file of the last two kinds.
Exit status 0: every other unit compiles and no row is stale. MSVC: needs cl's environment (check.py sets it).
"""
import argparse
import json
import os
import re
import shlex
import subprocess
import sys
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path

RECK2 = Path(__file__).resolve().parents[2]
OURS = [RECK2 / "include", RECK2 / "tools/ck-load"]  # what the player and the headers of the folder take from here
ERROR = re.compile(r"^\s*(.+?)(?:\(\d+\)|:\d+:\d+): (?:fatal )?error\b")


def slashes(path):
    return str(path).replace("\\", "/")


def command(entry, old, new, compiler):
    """The unit's own command as (arguments, is it cl), for syntax only and with the folder `new` in place of `old`."""
    line = entry["command"]
    if "cl.exe" in line.split(" ", 1)[0].lower():
        line = re.sub(r" (/Fo|/Fd)\S+| (/FS|/Zi|/O2|/Ob1|-c)(?= )", "", line)
        line = line.replace(f"-I{old}", " ".join(f"-I{folder}" for folder in [new, *OURS]))
        return line.replace(" /nologo", " /nologo /Zs /w /showIncludes", 1), True
    args = shlex.split(line)
    if "-o" in args:
        at = args.index("-o")
        del args[at:at + 2]
    args = [a for a in args if a != "-c"] + ["-fsyntax-only", "-w", *(f"-I{folder}" for folder in OURS)]
    at = next(i for i, a in enumerate(args) if a.endswith(old))
    args[at] = args[at].replace(old, new)
    if compiler:
        args[0] = compiler
    return args, False


def compile_unit(entry, old, new, compiler):
    """The errors of the unit, one line each."""
    args, is_cl = command(entry, old, new, compiler)
    r = subprocess.run(args, cwd=entry["directory"], stdout=subprocess.PIPE, stderr=subprocess.STDOUT)
    errors = []
    for line in r.stdout.decode("utf-8", errors="replace").splitlines():
        if ERROR.search(line):
            errors.append(line.strip())
        elif is_cl and slashes(old).lower() + "/" in slashes(line).lower() and ": error" not in line:
            errors.append(f"reads a header of the folder that was exchanged: error: {line.strip()}")
    if r.returncode != 0 and not errors:
        errors.append(f"error: exit {r.returncode}")
    return errors


def main():
    p = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    p.add_argument("--database", type=Path, required=True)
    p.add_argument("--from", dest="old", required=True)
    p.add_argument("--to", dest="new", required=True)
    p.add_argument("--log", type=Path, required=True)
    p.add_argument("--known", type=Path)
    p.add_argument("--only", default="")
    p.add_argument("--compiler", default="")
    p.add_argument("--jobs", type=int, default=4)
    a = p.parse_args()
    leaves, later, theirs = set(), set(), set()
    if a.known:
        for row in a.known.read_text(encoding="utf-8").splitlines():
            if row and not row.startswith("#"):
                end, kind, _ = row.split("\t")
                {"leaves": leaves, "later": later, "theirs": theirs}.get(kind, set()).add("/" + end)

    old = os.path.normpath(a.old) if os.name == "nt" else a.old
    units = [e for e in json.loads(a.database.read_text()) if e["file"].endswith((".cpp", ".cxx")) and
             a.only in slashes(e["file"]) and re.search(re.escape(old) + r"(?=[\s\"])", e["command"])]
    remaining = [e for e in units if not slashes(e["file"]).endswith(tuple(leaves))]
    with ThreadPoolExecutor(a.jobs) as pool:
        results = list(pool.map(lambda e: compile_unit(e, old, a.new, a.compiler), remaining))

    def row_of(error):
        found = ERROR.search(error)
        return found and next((end for end in later | theirs if slashes(found[1]).endswith(end)), None)

    failed = [(e, errors) for e, errors in zip(remaining, results) if errors]
    known = [(e, errors) for e, errors in failed if all(map(row_of, errors))]
    bad = [x for x in failed if x not in known]
    stale = later - {row_of(error) for _, errors in failed for error in errors} if not a.only else set()
    with open(a.log, "w", encoding="utf-8") as log:
        for title, group in (("FAILS", bad), ("KNOWN", known)):
            for entry, errors in group:
                print(f"=== {title}: {slashes(entry['file'])}", *errors, sep="\n", file=log)
    print(f"compile check: {len(remaining)} units, {len(remaining) - len(failed)} compile, {len(bad)} fail, "
          f"{len(known)} known to fail; {len(units) - len(remaining)} files left out")
    for title, group in (("fails", bad), ("known", known)):
        for entry, errors in group:
            print(f"  {title}: {slashes(entry['file'])} ({len(errors)} errors)")
    for end in sorted(stale):
        print(f"  stale row in the table of known failures: no error lies in {end[1:]}")
    return 1 if bad or stale else 0


if __name__ == "__main__":
    sys.exit(main())
