"""The check of sdk/ck over the headless engine: every source of it that is rebuilt compiles unchanged.

    python sdk/check/check.py --studio <checkout of BallanceTASStudio with its submodules> --out DIR
                              [--compiler clang++]

It needs the engine's sources and what its configure step needs (engine/build/build_engine.py of the Studio names it),
so it is run by hand; what can be checked without them is in sdk/CMakeLists.txt and runs with every RECK2_CK build.
In DIR it
  1. exports the engine at the Studio's commit STUDIO with the patches of sdk/patches/order.txt and configures it;
  2. makes the SDK folder from the CK2 headers of that tree (make_sdk.cmake);
  3. looks for script bits asked of a CKObject's flag word, which has none of them any more;
  4. checks the members (members.py) and compiles every unit that sees CK2 against the SDK folder (compile_check.py).
known.tsv says what is not expected to compile, and why. A second run uses the tree that is there.

Not looked at: reCK2's own code on the CK API (src/ck, src/blocks, hosts/lean, hosts/image), which does not compile
against sdk/ck yet, and what only the client with a window has (its managers for input, sound and MIDI, the MIDI blocks,
the picture and video readers, the player itself).
"""
import argparse
import io
import os
import re
import shutil
import subprocess
import sys
import tarfile
from pathlib import Path

HERE = Path(__file__).resolve().parent
RECK2 = HERE.parents[1]
STUDIO = "6cca9be137e920a722c161673ba04a3c8ce025c8"  # the Studio commit the patches of hosts/ are for
CK2 = "submodule/Ballanced/Source/CK2"
SCRIPT_BITS = re.compile(r"ObjectFlags\s*\(.*(CK_OBJECT_(IO|PARAM|BEHAVIORLINK)\w*MASK|CK_BEHAVIORIO_|"
                         r"CKBEHAVIORLINK_|CK_PARAMETER(IN|OUT)_)")


def export(studio, out):
    """The Studio's own engine recipe, with our patches beside its own."""
    tar = subprocess.run(["git", "-c", "core.autocrlf=false", "-C", str(studio), "archive", STUDIO, "engine", "proto"],
                         check=True, capture_output=True).stdout
    with tarfile.open(fileobj=io.BytesIO(tar)) as t:
        t.extractall(out / "studio", filter="data")
    for line in (RECK2 / "sdk/patches/order.txt").read_text(encoding="utf-8").splitlines():
        if line and not line.startswith("#"):
            shutil.copy2(RECK2 / line, out / "studio/engine/patches/common")
    for file in (RECK2 / "hosts/unwatched").glob("*.*"):  # 0103 and 0109 compile them
        shutil.copy2(file, out / "studio/engine/host")


def configure(studio, out):
    """Runs the recipe up to the compile database; of the build only the headers that a build step puts in place."""
    sys.path.insert(0, str(out / "studio/engine/build"))
    import build_engine
    build_engine.BMMO, build_engine.SDL = studio / "third_party/BallanceMMO", studio / "third_party/SDL"
    run = subprocess.run

    def short(command, *args, **options):
        if command[0] == "cmd":  # Windows: the steps are in a batch file
            steps = Path(command[2])
            steps.write_text(steps.read_text().replace(" -G Ninja", " -G Ninja -DCMAKE_EXPORT_COMPILE_COMMANDS=ON")
                             .replace("--target BallanceMMOSimTool", "--target ivp_public_headers"))
        elif "BallanceMMOSimTool" in command:
            command = ["ivp_public_headers" if a == "BallanceMMOSimTool" else a for a in command]
        elif "-S" in command:
            command = [*command, "-DCMAKE_EXPORT_COMPILE_COMMANDS=ON"]
        return run(command, *args, **options)

    build_engine.subprocess.run = short
    sys.argv = ["build_engine.py", "--flavour", "x64soft", "--out", str(out / "engine"), "--jobs", "4"]
    try:
        return build_engine.main()
    finally:
        build_engine.subprocess.run = run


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
    p.add_argument("--out", type=Path, required=True)
    p.add_argument("--compiler", default="", help="in place of the database's (GCC and Clang take the same options)")
    a = p.parse_args()
    out, src, build = a.out.resolve(), a.out.resolve() / "engine/src", a.out.resolve() / "engine/build"
    if not (build / "compile_commands.json").exists():
        out.mkdir(parents=True, exist_ok=True)
        export(a.studio.resolve(), out)
        if configure(a.studio.resolve(), out):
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
    print("CHECK FAILED" if failed else "CHECK OK")
    return 1 if failed else 0


if __name__ == "__main__":
    sys.exit(main())
