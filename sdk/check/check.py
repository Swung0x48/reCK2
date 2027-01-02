"""The check of sdk/ck over the headless engine: every source of it that is rebuilt compiles unchanged.

    python sdk/check/check.py --studio <checkout of BallanceTASStudio with its submodules> --out DIR
                              [--bmmo <clone of BallanceMMO>] [--ck2 <clone of CK2>] [--vxmath <clone of VxMath>]
                              [--mimalloc <clone of mimalloc>]
                              [--compiler clang++]

It needs the engine's sources and what its configure step needs (engine/build/build_engine.py of the Studio names it),
so it is run by hand (the clones: ../engine.py); what can be checked without them is in sdk/CMakeLists.txt and runs
with every RECK2_CK build.
In DIR it
  1. takes the engine with the patches of sdk/patches/order.txt and configures it (../engine.py);
  2. makes the SDK folder from the CK2 headers of that tree (make_sdk.cmake);
  3. looks for script bits asked of a CKObject's flag word, which has none of them any more;
  4. checks the members (members.py) and compiles every unit that sees CK2 against the SDK folder (compile_check.py);
  5. compares the public interface of those headers with the one before the patches (signatures.py);
  6. compiles one source against both, as a host would be (same_source.py).
known.tsv says what is not expected to compile, and why. A second run uses the tree that is there.

The reference image uses CK2's own classes. The RECK2_CK build checks src/ck and src/classes against sdk/ck.
This check also leaves out the windowed client's input, sound and MIDI managers, the MIDI blocks,
the picture and video readers and the player itself.
"""
import argparse
import os
import re
import subprocess
import sys
from pathlib import Path

HERE = Path(__file__).resolve().parent
RECK2 = HERE.parents[1]
sys.path.insert(0, str(HERE.parent))
import engine  # noqa: E402  (../engine.py)

CK2 = "submodule/Ballanced/Source/CK2"
SCRIPT_BITS = re.compile(r"ObjectFlags\s*\(.*(CK_OBJECT_(IO|PARAM|BEHAVIORLINK)\w*MASK|CK_BEHAVIORIO_|"
                         r"CKBEHAVIORLINK_|CK_PARAMETER(IN|OUT)_)")


def compiler_environment(steps):
    """cl's environment, from the batch file the recipe made."""
    call = next(line for line in steps.read_text().splitlines() if line.startswith("call ")).split(" >nul")[0]
    shown = subprocess.run(f'cmd /s /c "{call} >nul && set"', capture_output=True, text=True, errors="replace").stdout
    os.environ.update(line.split("=", 1) for line in shown.splitlines() if "=" in line[1:])


def known_rows(kind):
    rows = (line.split("\t") for line in (HERE / "known.tsv").read_text(encoding="utf-8").splitlines()
            if line and not line.startswith("#"))
    return {path for path, k, _ in rows if k == kind}


def script_bits(src):
    """The lines that ask a flag word for a script bit, but for the files that leave and those known to ask rightly."""
    known = known_rows("leaves") | known_rows("bits")
    hits = []
    for folder in ("submodule/Ballanced/Source", "BallanceMMOCommon", "BallanceMMOServer"):
        for file in sorted((src / folder).rglob("*.cpp")) + sorted((src / folder).rglob("*.h*")):
            path = file.relative_to(src).as_posix()
            if any(path.endswith("/" + end) for end in known) or (RECK2 / "sdk/ck" / file.name).exists():
                continue
            for number, line in enumerate(file.read_text(encoding="utf-8", errors="replace").splitlines(), 1):
                if SCRIPT_BITS.search(line):
                    hits.append(f"{path}:{number}: {line.strip()}")
    print(f"script bits of a flag word: {len(hits)} places not known", *hits, sep="\n  ", flush=True)
    return 1 if hits else 0


def main():
    p = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    p.add_argument("--studio", type=Path, required=True)
    p.add_argument("--bmmo", type=Path)
    p.add_argument("--ck2", type=Path)
    p.add_argument("--vxmath", type=Path)
    p.add_argument("--mimalloc", type=Path)
    p.add_argument("--out", type=Path, required=True)
    p.add_argument("--compiler", default="", help="in place of the database's (GCC and Clang take the same options)")
    a = p.parse_args()
    out, src, build = a.out.resolve(), a.out.resolve() / "engine/src", a.out.resolve() / "engine/build"
    if not (build / "compile_commands.json").exists():
        studio = a.studio.resolve()
        given = engine.clones(studio, a.bmmo, a.ck2, a.vxmath, a.mimalloc)
        out.mkdir(parents=True, exist_ok=True)
        engine.export(studio, out)
        # Of the build only the headers that a step of it puts in place.
        if engine.recipe(studio, given, out, "ivp_public_headers", ["-DCMAKE_EXPORT_COMPILE_COMMANDS=ON"]):
            return 1
    if os.name == "nt":
        compiler_environment(out / "engine/build_steps.bat")
    theirs, sdk = src / CK2 / "include", out / "sdk"
    subprocess.run(["cmake", f"-DCK2_INCLUDE={theirs.as_posix()}", f"-DSDK={sdk.as_posix()}",
                    "-P", str(RECK2 / "sdk/make_sdk.cmake")], check=True)
    failed = script_bits(src)
    failed += subprocess.run([sys.executable, HERE / "members.py", "--headers", theirs, "--own", RECK2 / "sdk/ck",
                              "--map", RECK2 / "docs/spec/ck-api-map.tsv"]).returncode
    failed += subprocess.run([sys.executable, HERE / "compile_check.py",
                              "--database", build / "compile_commands.json", "--from", theirs, "--to", sdk.as_posix(),
                              "--known", HERE / "known.tsv", "--log", out / f"{a.compiler or 'compile'}.log",
                              "--compiler", a.compiler]).returncode
    clone = engine.clones(a.studio.resolve(), a.bmmo, a.ck2, a.vxmath, a.mimalloc)["CK2"]
    failed += subprocess.run([sys.executable, HERE / "signatures.py", "--ck2", clone, "--headers", theirs]).returncode
    failed += subprocess.run([sys.executable, HERE / "same_source.py", "--ck2", clone, "--database",
                              build / "compile_commands.json", "--to", sdk.as_posix(), "--work", out / "same_source",
                              "--compiler", a.compiler]).returncode
    print("CHECK FAILED" if failed else "CHECK OK")
    return 1 if failed else 0


if __name__ == "__main__":
    sys.exit(main())
