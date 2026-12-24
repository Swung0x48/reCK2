"""Compiles, for syntax only, every unit of a build that sees the CK2 headers, against another CK2 include folder.

    compile_check.py --database build/compile_commands.json --from <CK2 include folder of that build> --to <SDK folder>
                     --log out.log [--known known.tsv] [--only TEXT] [--compiler clang++] [--jobs 4]

The database names every unit with its own options; only the include folder is exchanged. A unit that fails is compiled
once more against the folder of the build: one that fails there too says nothing about the new folder and is listed apart.
known.tsv (path end, kind, reason) names the units that are not expected to compile, with why:
  leaves  the file is not part of the new build (left out here)
  later   the file takes a field and is changed in a later step; it must fail, or the row is stale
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

RECK2 = Path(__file__).resolve().parents[2] / "include"
ERROR = re.compile(r"(?:\((\d+)\)|:(\d+):\d+): (?:fatal )?error:? ?(C\d+|)")


def slashes(path):
    return str(path).replace("\\", "/")


def command(entry, old, new, compiler):
    """The unit's own command as (arguments, is it cl), for syntax only and with the folder `new` in place of `old`."""
    line = entry["command"]
    if "cl.exe" in line.split(" ", 1)[0].lower():
        line = re.sub(r" (/Fo|/Fd)\S+| (/FS|/Zi|/O2|/Ob1|-c)(?= )", "", line)
        line = line.replace(f"-I{old}", f"-I{new} -I{RECK2}") if new else line
        return line.replace(" /nologo", " /nologo /Zs /w /showIncludes", 1), True
    args = shlex.split(line)
    if "-o" in args:
        at = args.index("-o")
        del args[at:at + 2]
    args = [a for a in args if a != "-c"] + ["-fsyntax-only", "-w"]
    if new:
        at = next(i for i, a in enumerate(args) if a.endswith(old))
        args[at] = args[at].replace(old, new)
        args[at:at] = ["-I", str(RECK2)]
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
        elif is_cl and new and slashes(old).lower() + "/" in slashes(line).lower() and ": error" not in line:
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
    known = {}
    if a.known:
        for row in a.known.read_text(encoding="utf-8").splitlines():
            if row and not row.startswith("#"):
                end, kind, reason = row.split("\t")
                known[end] = (kind, reason)

    def row_of(entry):
        return next((end for end in known if slashes(entry["file"]).endswith("/" + end)), None)

    old = os.path.normpath(a.old) if os.name == "nt" else a.old
    units = [e for e in json.loads(a.database.read_text()) if e["file"].endswith((".cpp", ".cxx")) and
             a.only in slashes(e["file"])]
    units = [e for e in units if re.search(re.escape(old) + r"(?=[\s\"])", e["command"])]
    left_out = [e for e in units if known.get(row_of(e), ("",))[0] == "leaves"]
    units = [e for e in units if e not in left_out]
    with ThreadPoolExecutor(a.jobs) as pool:
        results = list(pool.map(lambda e: compile_unit(e, old, a.new, a.compiler), units))
        failed = [(e, r) for e, r in zip(units, results) if r]
        before = list(pool.map(lambda x: compile_unit(x[0], old, "", a.compiler), failed))

    bad, later, other = [], [], []
    for (entry, errors), old_errors in zip(failed, before):
        (other if old_errors else later if row_of(entry) else bad).append((entry, errors))
    hit = {row_of(e) for e, _ in later}
    stale = [end for end, (kind, _) in known.items()
             if kind == "later" and end not in hit and any(row_of(e) == end for e in units)]
    with open(a.log, "w", encoding="utf-8") as log:
        for title, group in (("FAILS", bad), ("KNOWN, LATER", later), ("FAILS WITH BOTH FOLDERS", other)):
            for entry, errors in group:
                print(f"=== {title}: {slashes(entry['file'])}", *errors, sep="\n", file=log)
    print(f"compile check: {len(units)} units, {len(units) - len(failed)} compile, {len(bad)} fail, {len(later)} known to "
          f"fail until a later step, {len(other)} fail with both folders; {len(left_out)} files left out")
    for title, group in (("fails", bad), ("known, later", later), ("fails with both", other)):
        for entry, errors in group:
            print(f"  {title}: {slashes(entry['file'])} ({len(errors)} errors)")
    for end in stale:
        print(f"  stale row in the table of known failures: {end} compiles")
    return 1 if bad or stale else 0


if __name__ == "__main__":
    sys.exit(main())
