"""The headless engine from its own build recipe, with the patches of this folder: sources, configure step, one target.

    python sdk/engine.py --studio <checkout of BallanceTASStudio with its submodules> --out DIR
                         [--bmmo <clone of BallanceMMO that holds BMMO_COMMIT, else STUDIO/third_party/BallanceMMO-x87>]
                         [--ck2 <clone of CK2 with its submodule, else STUDIO/third_party/CK2>]
                         [--reference] [--target ck_load|BallanceMMOSimTool] [--jobs 6]

builds the program TARGET, ck_load or the player, in DIR/engine/build: the other CK2 implementation less its script
classes, compiled against the CK SDK, with reCK2's library in their place (engine.cmake). --reference builds the same
world with that implementation's own script classes, for comparison; ck_load only. The two need a DIR each.
When only the link fails, DIR/missing.tsv lists the names it misses and who asks for them. Virtual members nobody calls
by name (Load, Save, Copy, PostLoad and the like) are not among them.
A second run keeps the sources of the first and builds what changed; a patch that changed needs a new DIR.

The recipe is engine/build/build_engine.py of the Studio, which says what its configure step needs. Two sources are not
the Studio's: CK2, the commit src/ck/CMakeLists.txt fetches, and BallanceMMO, BMMO_COMMIT; both come from the clones, and
submodules that BallanceMMO's clone does not hold from the Studio's. Nothing of the engine is copied into this repository.
sdk/check/check.py uses the same sources.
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

RECK2 = Path(__file__).resolve().parents[1]
STUDIO = "6cca9be137e920a722c161673ba04a3c8ce025c8"  # the Studio commit the patches are for
BMMO_COMMIT = "34a692125b55d2647950a0cd5fe8c6f9454a859d"  # check_pins: what moves with it
BMMO_HAS = "0002-tt-extra-x87.diff"  # the Studio's patch whose change that commit holds
CK2_COMMIT = re.search(r"/CK2\.git ([0-9a-f]{40})\)", (RECK2 / "src/ck/CMakeLists.txt").read_text(encoding="utf-8"))[1]
CK2_PLACE = "submodule/Ballanced/Source/CK2"  # in the sources of the engine


def patches(reference=False):
    """The patches in their order; for the reference without those that call reCK2's classes."""
    lines = (RECK2 / "sdk/patches/order.txt").read_text(encoding="utf-8").splitlines()
    rows = [line.split() for line in lines if line and not line.startswith("#")]
    return [RECK2 / row[0] for row in rows if not (reference and "own" in row[1:])]


def export(studio, out, reference=False):
    """The Studio's own engine recipe, with our patches beside its own and those of the player (hosts/own) in it."""
    tar = subprocess.run(["git", "-c", "core.autocrlf=false", "-C", str(studio), "archive", STUDIO, "engine", "proto"],
                         check=True, capture_output=True).stdout
    with tarfile.open(fileobj=io.BytesIO(tar)) as t:
        t.extractall(out / "studio", filter="data")
    (out / "studio/engine/patches/common" / BMMO_HAS).unlink()
    for patch in patches(reference):
        shutil.copy2(patch, out / "studio/engine/patches/common")
    for file in (RECK2 / "hosts/unwatched").glob("*.*"):  # 0103 and 0109 compile them
        shutil.copy2(file, out / "studio/engine/host")
    for patch in [] if reference else sorted((RECK2 / "hosts/own").glob("*.diff")):
        # The folder lies in no repository of its own: without the ceiling git would look for one above it.
        subprocess.run(["git", "apply", "-p1", str(patch)], cwd=out / "studio", check=True,
                       env=dict(os.environ, GIT_CEILING_DIRECTORIES=str(out)))


def check_pins(bmmo):
    """Ends the program unless every place that names a part of BMMO_COMMIT's tree names the commit which that tree pins."""
    def pinned(repo, commit, place):
        found = subprocess.run(["git", "-C", str(repo), "rev-parse", "--verify", "--quiet", f"{commit}:{place}"],
                               capture_output=True, text=True).stdout.strip()
        return found or sys.exit(f"{repo} does not hold {commit} with {place}")

    ballanced = bmmo / "submodule/Ballanced"
    commit = pinned(bmmo, BMMO_COMMIT, "submodule/Ballanced")
    blocks, vxmath = (pinned(ballanced, commit, f"Source/{name}") for name in ("BuildingBlocks", "VxMath"))
    libx87 = ballanced / "Source/VxMath/deps/libx87"
    # Its tree and not its commit: UPSTREAM names the commit in doyaGu's repository, the submodule one of the fork.
    tree = pinned(libx87, pinned(ballanced / "Source/VxMath", vxmath, "deps/libx87") + "^{tree}", "")
    for file, before, wanted in (("hosts/tas-studio/0015-newer-physics.diff", r'\+BMMO_COMMIT = "', BMMO_COMMIT),
                                 ("src/ck/CMakeLists.txt", r"/CKBuildingBlocks\.git ", blocks),
                                 ("CMakeLists.txt", r"/VxMath\.git ", vxmath),
                                 ("third_party/libx87/UPSTREAM", r"Tree: +", tree)):
        named = re.search(before + "([0-9a-f]{40})", (RECK2 / file).read_text(encoding="utf-8"))
        if not named or named[1] != wanted:
            sys.exit(f"{file} names {named and named[1]}, but BallanceMMO {BMMO_COMMIT[:8]} goes with {wanted}")


def clones(studio, bmmo=None, ck2=None):
    """Where BallanceMMO and CK2 are taken from: the folders named, else the Studio's."""
    bmmo = (bmmo or studio / "third_party/BallanceMMO-x87").resolve()
    check_pins(bmmo)
    return bmmo, (ck2 or studio / "third_party/CK2").resolve()


def recipe(studio, bmmo, ck2, out, target, options=(), jobs=4):
    """Runs the recipe with our BallanceMMO and CK2, more CMake options and for another target than the player. Its exit
    status."""
    sys.path.insert(0, str(out / "studio/engine/build"))
    import build_engine
    build_engine.BMMO, build_engine.SDL = bmmo, studio / "third_party/SDL"
    run, git = subprocess.run, build_engine.git
    export_tree, tree_hash = build_engine.export_tree, build_engine.tree_hash
    submodules = studio / "third_party/BallanceMMO"

    def export_ours(repo, commit, dest, prefix, log):
        source = (ck2, CK2_COMMIT) if prefix == CK2_PLACE else (repo, commit)
        export_tree(*source, dest, prefix, log)
        while missing := next((line for line in log if line.endswith("(left out)")
                               and (submodules / line.split()[0] / ".git").exists()), None):
            log.remove(missing)
            place, pinned = missing.split()[:2]
            export_ours(submodules / place, pinned, dest, place, log)

    # The recipe takes the commit that is checked out; a clone may hold several.
    build_engine.git = lambda repo, *args: (
        BMMO_COMMIT.encode() if (repo, *args) == (bmmo, "rev-parse", "HEAD") else git(repo, *args))
    # Both the build id and the stamp that says whether the sources can be used again are made of these hashes.
    ours = f"bmmo {BMMO_COMMIT}\nck2 {CK2_COMMIT}\n".encode()
    build_engine.tree_hash = lambda files, prefix=b"": tree_hash(files, prefix + ours)
    build_engine.export_tree = export_ours

    def changed(command, *args, **kwargs):
        if command[0] == "cmd":  # Windows: the steps are in a batch file
            steps = Path(command[2])
            steps.write_text(steps.read_text().replace(" -G Ninja", " -G Ninja " + subprocess.list2cmdline(options))
                             .replace("--target BallanceMMOSimTool", f"--target {target}"))
        elif "BallanceMMOSimTool" in command:
            command = [target if a == "BallanceMMOSimTool" else a for a in command]
        elif "-S" in command:
            command = [*command, *options]
        return run(command, *args, **kwargs)

    build_engine.subprocess.run = changed
    sys.argv = ["build_engine.py", "--flavour", "x64soft", "--out", str(out / "engine"), "--jobs", str(jobs), "--reuse-src"]
    try:
        return build_engine.main()
    finally:
        build_engine.subprocess.run = run


def missing_names(log):
    """What the linker asked for and did not find: {name: the object files that ask}. Its words are in any language."""
    found = {}
    msvc = re.compile(r'(.*) : error LNK20(?:01|19): (?:[^"]*"(.*?)" \(\?|.*?(\w+)$)')
    gnu = re.compile(r"(.*)undefined reference to [`'](.*)()'")
    for line in log.read_text(encoding="utf-8", errors="replace").splitlines():
        if m := msvc.match(line) or gnu.match(line):
            source = re.findall(r"(\w+)\.c(?:pp)?\b", m[1])
            found.setdefault(m[2] or m[3], set()).add(source[-1] if source else m[1].strip())
    return found


def main():
    p = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    p.add_argument("--studio", type=Path, required=True)
    p.add_argument("--bmmo", type=Path)
    p.add_argument("--ck2", type=Path)
    p.add_argument("--out", type=Path, required=True)
    p.add_argument("--reference", action="store_true")
    p.add_argument("--target", default="ck_load")
    p.add_argument("--jobs", type=int, default=6)
    a = p.parse_args()
    studio, out = a.studio.resolve(), a.out.resolve()
    bmmo, ck2 = clones(studio, a.bmmo, a.ck2)
    if not (out / "studio").exists():
        export(studio, out, a.reference)
    options = [f"-DCMAKE_PROJECT_BallanceMMO_INCLUDE={(RECK2 / 'sdk/engine.cmake').as_posix()}",
               f"-DRECK2_OWN_CLASSES={'OFF' if a.reference else 'ON'}", "-DCMAKE_EXPORT_COMPILE_COMMANDS=ON",
               f"-DRECK2_VXMATH_DIR={(out / 'engine/src/submodule/Ballanced/Source/VxMath').as_posix()}"]
    if os.name == "nt":  # CMake's own is /INCREMENTAL, whose jump table slows the scripts by a tenth
        options.append("-DCMAKE_EXE_LINKER_FLAGS_RELWITHDEBINFO=/debug /INCREMENTAL:NO")
    log, table = out / "engine/build.log", out / "missing.tsv"
    for old in (log, table):  # of an earlier run
        old.unlink(missing_ok=True)
    status = recipe(studio, bmmo, ck2, out, a.target, options, a.jobs)
    missing = missing_names(log) if status and log.exists() else {}
    if missing:
        rows = "".join(f"{name}\t{' '.join(sorted(who))}\n" for name, who in sorted(missing.items()))
        table.write_text(rows, encoding="utf-8")
        print(f"the link misses {len(missing)} names: {table}")
    return status


if __name__ == "__main__":
    sys.exit(main())
