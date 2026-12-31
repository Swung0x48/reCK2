"""The headless engine from its own build recipe, with the patches of this folder: sources, configure step, one target.

    python sdk/engine.py --studio <checkout of BallanceTASStudio with its submodules> --out DIR
                         [--bmmo CLONE] [--ck2 CLONE] [--vxmath CLONE] [--mimalloc CLONE]
                         [--allocator mimalloc|system] [--collect-on-exit] [--reference | --census] [--target ck_load|BallanceMMOSimTool] [--jobs 6] [--behavior-debug]
                         [--x86] [--sources]

builds the program TARGET, ck_load or the player, in DIR/engine/build: the other CK2 implementation less its script
classes, compiled against the CK SDK, with reCK2's library in their place (engine.cmake). --reference builds the same
world with CK2's own script classes. The CK2 player can also export its states, and has stand-ins for --needs.
--census adds per-behavior counts to that player. Use one output directory per configuration.
When only the link fails, DIR/missing.tsv lists the names it misses and who asks for them. Virtual members nobody calls
by name (Load, Save, Copy, PostLoad and the like) are not among them.
Use a new DIR after changing a pin, a patch or the choice of player.

The Studio recipe supplies the configure options. resolved.py exports the pinned NeMo2 modules beside Player. The commit of every
source is that of inputs.txt. It is taken out of the first clone that holds it: the one given here for BallanceMMO, CK2,
VxMath or mimalloc, else a clone by input name in STUDIO/third_party/engine, where the Studio's fetch_sources.py puts them;
then the submodules of BallanceMMO's clone. Without that folder STUDIO/third_party is searched the same way, with
BallanceMMO in BallanceMMO-x87. Nothing of the engine is copied into this repository. sdk/check/check.py uses the same sources.
--x86: a 32-bit program, on Windows only; BTS_VCPKG_INSTALLED_X86 names its packages.
--behavior-debug: build the player with optional behavior counts and verification. Off by default.
--sources: nothing is configured or built. DIR/engine/src holds the sources, the same for every system, and
DIR/engine/options.cmake the options the recipe configures them with: what tools/stencils/make.py makes a table from.
--allocator: whose new and delete the program has (allocator.cmake); ck_load has always the system's.
--collect-on-exit: with mimalloc, it returns its free pages before the process ends (RECK2_ALLOCATOR_COLLECT_ON_EXIT).
"""
import argparse
import os
import re
import subprocess
import sys
from pathlib import Path

import inputs
import resolved

RECK2 = Path(__file__).resolve().parents[1]


def patches(mode):
    """The library patches of patches/order.txt for a mode: own, reference, census, or sdk for only the common ones."""
    rows = [line.split() for line in (RECK2 / "sdk/patches/order.txt").read_text(encoding="utf-8").splitlines()
            if line and not line.startswith("#")]
    return [RECK2 / path for path, *modes in rows if not modes or mode in modes]


def options(mode, src, allocator="mimalloc", collect_on_exit=False, behavior_debug=False):
    """The CMake options that join reCK2 to the engine whose sources are in src."""
    own = mode == "own"
    found = [f"-DCMAKE_PROJECT_BallanceMMO_INCLUDE={(RECK2 / 'sdk/engine.cmake').as_posix()}",
             f"-DRECK2_OWN_CLASSES={'ON' if own else 'OFF'}", "-DCMAKE_EXPORT_COMPILE_COMMANDS=ON",
             f"-DCK_ENABLE_SCRIPT_ADAPTER={'ON' if own else 'OFF'}",
             f"-DRECK2_REFERENCE_PLAYER={'ON' if mode in ('reference', 'census') else 'OFF'}",
             f"-DRECK2_VXMATH_DIR={(src / 'submodule/Ballanced/Source/VxMath').as_posix()}"]
    if own:
        found.append(f"-DRECK2_BEHAVIOR_DEBUG={'ON' if behavior_debug else 'OFF'}")
    if os.name == "nt" and own:
        # CMake's own with /Ob1, which inlines only what says `inline`: here the compiler chooses, as GCC and Clang do anyway.
        found += [f"-DCMAKE_{language}_FLAGS_RELWITHDEBINFO=/Zi /O2 /Ob2 /DNDEBUG" for language in ("C", "CXX")]
    if own:
        found += [f"-DRECK2_ALLOCATOR={allocator}", f"-DRECK2_ALLOCATOR_COLLECT_ON_EXIT={'ON' if collect_on_exit else 'OFF'}",
                  f"-DRECK2_MIMALLOC_DIR={(src / 'submodule/mimalloc').as_posix()}"]
    if os.name == "nt":  # CMake's own is /INCREMENTAL, whose jump table slows the scripts by a tenth
        found.append("-DCMAKE_EXE_LINKER_FLAGS_RELWITHDEBINFO=/debug /INCREMENTAL:NO")
    return found


def export(studio, out):
    """The pinned Studio, whose recipe and host the build uses."""
    inputs.export_studio(studio, out / "studio")


def sources(studio):
    folder = studio / "third_party/engine"
    return folder if folder.is_dir() else studio / "third_party"


def clones(studio, bmmo=None, ck2=None, vxmath=None, mimalloc=None):
    """{name: clone} of the inputs that are not the Studio's: the folders given, else those of sources()."""
    folder = sources(studio)
    host = folder / ("BallanceMMO" if folder.name == "engine" else "BallanceMMO-x87")
    found = {"BallanceMMO": bmmo or host, "CK2": ck2 or folder / "CK2", "VxMath": vxmath or folder / "VxMath",
             "mimalloc": mimalloc or folder / "mimalloc"}
    return {name: clone.resolve() for name, clone in found.items()}


def recipe(studio, given, out, target, options=(), jobs=4, x86=False, render=False, mode="own"):
    """Runs the recipe with the inputs of the table (given: what clones() returns), these CMake options and for another
    target than the player; without a target it ends when the sources are there. Its exit status."""
    sys.path.insert(0, str(out / "studio/engine/build"))
    import build_engine
    build_engine.FLAVOURS["x86soft"] = "x86"  # x64soft for the other machine; the Studio has none
    flavor = "x86soft" if x86 else "render" if render else "x64soft"
    return build_engine.main(["--flavour", flavor, "--out", str(out / "engine"), "--jobs", str(jobs), "--reuse-src"],
                             mode=mode, given=given, sources=sources(studio), sdl=studio / "third_party/SDL",
                             options=list(options), target=target)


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
    p.add_argument("--census", action="store_true", help="Build the counting CK2 player")
    p.add_argument("--target", default="ck_load")
    flavor = p.add_mutually_exclusive_group()
    flavor.add_argument("--x86", action="store_true")
    flavor.add_argument("--render", action="store_true", help="Studio player with a hidden OpenGL window")
    p.add_argument("--sources", action="store_true")
    p.add_argument("--behavior-debug", action="store_true", help="Build the player with behavior diagnostics")
    p.add_argument("--jobs", type=int, default=6)
    a = p.parse_args()
    mode = "own"
    if a.census:
        mode = "census"
        a.target = "BallanceMMOSimTool"
    elif a.reference:
        mode = "reference" if a.target == "BallanceMMOSimTool" else "sdk"
    studio, out = a.studio.resolve(), a.out.resolve()
    given = clones(studio, a.bmmo, a.ck2, a.vxmath, a.mimalloc)
    if not (out / "studio").exists():
        export(studio, out)
    if a.sources:
        return recipe(studio, given, out, None, render=a.render, mode=mode)
    log, table = out / "engine/build.log", out / "missing.tsv"
    for old in (log, table):  # of an earlier run
        old.unlink(missing_ok=True)
    status = recipe(studio, given, out, a.target, options(mode, out / "engine/src", a.allocator, a.collect_on_exit, a.behavior_debug),
                    a.jobs, a.x86, a.render, mode)
    missing = missing_names(log) if status and log.exists() else {}
    if missing:
        rows = "".join(f"{name}\t{' '.join(sorted(who))}\n" for name, who in sorted(missing.items()))
        table.write_text(rows, encoding="utf-8")
        print(f"the link misses {len(missing)} names: {table}")
    return status


if __name__ == "__main__":
    sys.exit(main())
