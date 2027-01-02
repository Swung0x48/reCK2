"""Compiles same_source.cpp, which is written for CK2, against CK2's headers as they are and against reCK2's.

    python sdk/check/same_source.py --ck2 <clone of CK2> --database build/compile_commands.json
                                    --to <SDK folder> --work DIR [--compiler clang++]

It is compiled for syntax only, with the options that the database has for CKDataArray.cpp and another folder in place of the
one where that finds CKAll.h. CK2's own headers are those of the
commit in sdk/inputs.txt, from the clone; they are written to DIR.
Exit status 0: both take it. MSVC: needs cl's environment (check.py sets it).
"""
import argparse
import json
import re
import sys
from pathlib import Path

import compile_check
import signatures

SOURCE = Path(__file__).resolve().with_suffix(".cpp")
LIKE = "CK2/src/CKDataArray.cpp"


def main():
    p = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    p.add_argument("--ck2", type=Path, required=True)
    p.add_argument("--database", type=Path, required=True)
    p.add_argument("--to", dest="new", required=True)
    p.add_argument("--work", type=Path, required=True)
    p.add_argument("--compiler", default="")
    a = p.parse_args()
    plain = a.work.resolve() / "plain"
    plain.mkdir(parents=True, exist_ok=True)
    for name, text in signatures.pinned(a.ck2).items():
        (plain / name).write_text(text, encoding="utf-8")
    entry = next(e for e in json.loads(a.database.read_text()) if compile_check.slashes(e["file"]).endswith(LIKE))
    old = next(f for f in re.findall(r"(?:-I|-isystem )(\S+)", entry["command"]) if (Path(f) / "CKAll.h").exists())
    entry["command"] = entry["command"].replace(entry["file"], str(SOURCE))
    sys.stdout.reconfigure(errors="replace")  # a compiler speaks any language
    failed = 0
    for what, headers in (("CK2", plain.as_posix()), ("reCK2", a.new)):
        errors = compile_check.compile_unit(entry, old, headers, a.compiler)
        print(f"{SOURCE.name} against the headers of {what}:", "FAILS" if errors else "compiles", *errors, sep="\n  ")
        failed += bool(errors)
    return 1 if failed else 0


if __name__ == "__main__":
    sys.exit(main())
