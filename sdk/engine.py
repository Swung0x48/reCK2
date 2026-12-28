"""The headless engine from its own build recipe, with the patches of this folder: sources, configure step, one target.

    python sdk/engine.py --studio <checkout of BallanceTASStudio with its submodules> --out DIR
                         [--bmmo CLONE] [--ck2 CLONE] [--vxmath CLONE] [--mimalloc CLONE]
                         [--allocator mimalloc|system] [--collect-on-exit] [--reference] [--target ck_load|BallanceMMOSimTool] [--jobs 6]
                         [--x86] [--sources]

builds the program TARGET, ck_load or the player, in DIR/engine/build: the other CK2 implementation less its script
classes, compiled against the CK SDK, with reCK2's library in their place (engine.cmake). --reference builds the same
world with that implementation's own script classes, for comparison; ck_load only. The two need a DIR each.
When only the link fails, DIR/missing.tsv lists the names it misses and who asks for them. Virtual members nobody calls
by name (Load, Save, Copy, PostLoad and the like) are not among them.
A second run keeps the sources of the first and builds what changed; a patch that changed needs a new DIR.

The recipe is engine/build/build_engine.py of the Studio, which says what its configure step needs. The commit of every
source is that of inputs.txt. It is taken out of the first clone that holds it: the one given here for BallanceMMO, CK2,
VxMath or mimalloc, else STUDIO/third_party/BallanceMMO-x87, CK2, VxMath and mimalloc; then the submodules of
BallanceMMO's clone; then those of the Studio's BallanceMMO. Nothing of the engine is copied into this repository. sdk/check/check.py uses the same sources.
--x86: a 32-bit program, on Windows only; BTS_VCPKG_INSTALLED_X86 names its packages.
--sources: nothing is configured or built. DIR/engine/src holds the sources, the same for every system, and
DIR/engine/options.cmake the options the recipe configures them with: what tools/stencils/make.py makes a table from.
--allocator: whose new and delete the program has (allocator.cmake); ck_load has always the system's.
--collect-on-exit: with mimalloc, it returns its free pages before the process ends (RECK2_ALLOCATOR_COLLECT_ON_EXIT).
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

import inputs

RECK2 = Path(__file__).resolve().parents[1]


def patches(reference=False):
    """The patches in their order; for the reference without those that call reCK2's classes."""
    lines = (RECK2 / "sdk/patches/order.txt").read_text(encoding="utf-8").splitlines()
    rows = [line.split() for line in lines if line and not line.startswith("#")]
    return [RECK2 / row[0] for row in rows if not (reference and "own" in row[1:])]


def export(studio, out, reference=False):
    """The Studio's own engine recipe, with our patches beside its own and those of the player (hosts/own) in it."""
    tar = subprocess.run(["git", "-c", "core.autocrlf=false", "-C", str(studio), "archive",
                          inputs.COMMIT["BallanceTASStudio"], "engine", "proto"],
                         check=True, capture_output=True).stdout
    with tarfile.open(fileobj=io.BytesIO(tar)) as t:
        # macOS's own Python 3.9 has no filters; the archive is git's own.
        t.extractall(out / "studio", **({"filter": "data"} if hasattr(tarfile, "data_filter") else {}))
    for patch in patches(reference):
        shutil.copy2(patch, out / "studio/engine/patches/common")
    for file in (RECK2 / "hosts/own").glob("host_needs.*"):  # 0112 compiles it
        shutil.copy2(file, out / "studio/engine/host")
    for patch in [] if reference else sorted((RECK2 / "hosts/own").glob("*.diff")):
        # The folder lies in no repository of its own: without the ceiling git would look for one above it.
        subprocess.run(["git", "apply", "-p1", str(patch)], cwd=out / "studio", check=True,
                       env=dict(os.environ, GIT_CEILING_DIRECTORIES=str(out)))


def holds(clone, commit):
    return (clone / ".git").exists() and not subprocess.run(["git", "-C", str(clone), "cat-file", "-e", commit + "^{commit}"],
                                                            stderr=subprocess.DEVNULL).returncode


def check_physics(clones):
    """Ends the program unless the table's Ballanced is what BallanceMMO's commit asks for, and its physics subtree
    is from that host's own blocks. The remaining blocks come from the upstream repository."""
    def named(input, what):
        clone = next((c for c in clones[input] if holds(c, what.split(":")[0])), None)
        if not clone:
            sys.exit(f"{input}: none of these clones holds {what}: {', '.join(map(str, clones[input]))}")
        return subprocess.run(["git", "-C", str(clone), "rev-parse", what],
                              check=True, capture_output=True, text=True).stdout.strip()

    ballanced, blocks = inputs.COMMIT["Ballanced"], inputs.COMMIT["HostPhysics"]
    asked = named("BallanceMMO", f"{inputs.COMMIT['BallanceMMO']}:submodule/Ballanced")
    if asked != ballanced:
        sys.exit(f"{inputs.TABLE}: Ballanced is {ballanced}, but the BallanceMMO of the table asks for {asked}")
    asked = named("Ballanced", f"{ballanced}:Source/BuildingBlocks")
    if asked != blocks:
        sys.exit(f"{inputs.TABLE}: HostPhysics {blocks} differs from {asked}, "
                 "which the Ballanced of the table asks for")


def clones(studio, bmmo=None, ck2=None, vxmath=None, mimalloc=None):
    """{name: clone} of the inputs that are not the Studio's: the folders given, else those in its third_party. Ends the
    program when a copy of what the table says is not like it, or its rows of the physics do not fit together."""
    found = {"BallanceMMO": bmmo or studio / "third_party/BallanceMMO-x87", "CK2": ck2 or studio / "third_party/CK2",
             "VxMath": vxmath or studio / "third_party/VxMath", "mimalloc": mimalloc or studio / "third_party/mimalloc"}
    text, wanted = inputs.patch()
    if text != wanted:
        sys.exit(f"{inputs.PATCH} is not made from {inputs.TABLE}: python sdk/inputs.py")
    # Where recipe() looks for these three.
    beside = (found["BallanceMMO"], studio / "third_party/BallanceMMO")
    check_physics({i.name: [clone / i.place for clone in beside] for i in inputs.INPUTS
                   if i.name in ("BallanceMMO", "Ballanced", "BuildingBlocks")})
    return {name: clone.resolve() for name, clone in found.items()}


class OnlySources(Exception):
    """The recipe is about to configure and was asked for the sources alone."""


def write_options(steps, file):
    """The recipe's own options for the engine, out of its configure step, as a file for cmake -C."""
    rows = [f'set({name} "{value}" CACHE STRING "")\n' for name, value in re.findall(r"-D((?:BMMO|BUILD)_\w+)=([^\s\"]+)", steps)]
    if not rows:
        sys.exit("the recipe configures the engine without an option that this knows")
    file.write_text("".join(rows), encoding="utf-8")


def recipe(studio, given, out, target, options=(), jobs=4, x86=False):
    """Runs the recipe with the inputs of the table (given: what clones() returns), more CMake options and for another
    target than the player; without a target it ends when the sources are there. Its exit status."""
    sys.path.insert(0, str(out / "studio/engine/build"))
    import build_engine
    bmmo = given["BallanceMMO"]
    build_engine.BMMO, build_engine.SDL = bmmo, studio / "third_party/SDL"
    run, git = subprocess.run, build_engine.git
    export_tree, tree_hash = build_engine.export_tree, build_engine.tree_hash
    submodules = studio / "third_party/BallanceMMO"
    table = {i.place: i for i in inputs.INPUTS}

    def export_ours(repo, commit, dest, prefix, log):
        name = prefix
        if prefix in table:
            name, _, commit, _ = table[prefix]
        source = str(Path(prefix).parent) if name == "HostPhysics" else prefix
        among = [given.get(name, repo), repo, bmmo / source, submodules / source]
        clone = next((c for c in among if holds(c, commit)), None)
        if not clone:
            sys.exit(f"{name}: none of these clones holds {commit}: {', '.join(map(str, among))}")
        if name == "HostPhysics":
            commit += ":physics_RT"
        export_tree(clone, commit, dest, prefix, log)
        if not prefix:  # no submodule brings it
            export_ours(given["mimalloc"], None, dest, "submodule/mimalloc", log)
        while missing := next((line for line in log if line.endswith("(left out)")
                               and (line.split()[0] in table or (submodules / line.split()[0] / ".git").exists()
                                    or (bmmo / line.split()[0] / ".git").exists())), None):
            log.remove(missing)
            place, pinned = missing.split()[:2]
            export_ours(submodules / place, pinned, dest, place, log)

    # The recipe takes the commit that is checked out; a clone may hold several.
    build_engine.git = lambda repo, *args: (
        inputs.COMMIT["BallanceMMO"].encode() if (repo, *args) == (bmmo, "rev-parse", "HEAD") else git(repo, *args))
    # Both the build id and the stamp that says whether the sources can be used again are made of these hashes.
    ours = "".join(f"{i.name} {i.commit}\n" for i in inputs.INPUTS).encode()
    build_engine.tree_hash = lambda files, prefix=b"": tree_hash(files, prefix + ours)
    build_engine.export_tree = export_ours

    def changed(command, *args, **kwargs):
        if not target and (command[0] == "cmd" or "-S" in command):
            steps = Path(command[2]).read_text() if command[0] == "cmd" else " ".join(command)
            write_options(steps, out / "engine/options.cmake")
            raise OnlySources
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
    if not target:  # the packages that Windows' configure step wants are not asked for
        build_engine.env_path = lambda name, default=None: default or name
    build_engine.FLAVOURS["x86soft"] = "x86"  # x64soft for the other machine; the Studio has none
    sys.argv = ["build_engine.py", "--flavour", "x86soft" if x86 else "x64soft", "--out", str(out / "engine"), "--jobs", str(jobs), "--reuse-src"]
    try:
        return build_engine.main()
    except OnlySources:
        return 0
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
    p.add_argument("--vxmath", type=Path)
    p.add_argument("--mimalloc", type=Path)
    p.add_argument("--allocator", choices=("mimalloc", "system"), default="mimalloc")
    p.add_argument("--collect-on-exit", action="store_true")
    p.add_argument("--out", type=Path, required=True)
    p.add_argument("--reference", action="store_true")
    p.add_argument("--target", default="ck_load")
    p.add_argument("--x86", action="store_true")
    p.add_argument("--sources", action="store_true")
    p.add_argument("--jobs", type=int, default=6)
    a = p.parse_args()
    studio, out = a.studio.resolve(), a.out.resolve()
    given = clones(studio, a.bmmo, a.ck2, a.vxmath, a.mimalloc)
    if not (out / "studio").exists():
        export(studio, out, a.reference)
    if a.sources:
        return recipe(studio, given, out, None)
    options = [f"-DCMAKE_PROJECT_BallanceMMO_INCLUDE={(RECK2 / 'sdk/engine.cmake').as_posix()}",
               f"-DRECK2_OWN_CLASSES={'OFF' if a.reference else 'ON'}", "-DCMAKE_EXPORT_COMPILE_COMMANDS=ON",
               f"-DRECK2_VXMATH_DIR={(out / 'engine/src/submodule/Ballanced/Source/VxMath').as_posix()}"]
    if os.name == "nt" and not a.reference:
        # CMake's own with /Ob1, which inlines only what says `inline`: here the compiler chooses, as GCC and Clang do anyway.
        options += [f"-DCMAKE_{language}_FLAGS_RELWITHDEBINFO=/Zi /O2 /Ob2 /DNDEBUG" for language in ("C", "CXX")]
    if not a.reference:
        options += [f"-DRECK2_ALLOCATOR={a.allocator}", f"-DRECK2_ALLOCATOR_COLLECT_ON_EXIT={'ON' if a.collect_on_exit else 'OFF'}",
                    f"-DRECK2_MIMALLOC_DIR={(out / 'engine/src/submodule/mimalloc').as_posix()}"]
    if os.name == "nt":  # CMake's own is /INCREMENTAL, whose jump table slows the scripts by a tenth
        options.append("-DCMAKE_EXE_LINKER_FLAGS_RELWITHDEBINFO=/debug /INCREMENTAL:NO")
    log, table = out / "engine/build.log", out / "missing.tsv"
    for old in (log, table):  # of an earlier run
        old.unlink(missing_ok=True)
    status = recipe(studio, given, out, a.target, options, a.jobs, a.x86)
    missing = missing_names(log) if status and log.exists() else {}
    if missing:
        rows = "".join(f"{name}\t{' '.join(sorted(who))}\n" for name, who in sorted(missing.items()))
        table.write_text(rows, encoding="utf-8")
        print(f"the link misses {len(missing)} names: {table}")
    return status


if __name__ == "__main__":
    sys.exit(main())
