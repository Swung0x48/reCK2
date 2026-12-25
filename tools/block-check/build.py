"""block-check in DIR/engine/build: an engine whose script classes are reCK2's (sdk/engine.py), with this tool in it.

    python tools/block-check/build.py --studio <checkout of BallanceTASStudio with its submodules> --out DIR [--jobs 4]
"""
import argparse
import sys
from pathlib import Path

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE.parents[1] / "sdk"))
import engine


def main():
    p = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    p.add_argument("--studio", type=Path, required=True)
    p.add_argument("--out", type=Path, required=True)
    p.add_argument("--jobs", type=int, default=4)
    a = p.parse_args()
    studio, out = a.studio.resolve(), a.out.resolve()
    if not (out / "studio").exists():
        engine.export(studio, out)
    options = [f"-DCMAKE_PROJECT_BallanceMMO_INCLUDE={(HERE / 'engine.cmake').as_posix()}", "-DRECK2_OWN_CLASSES=ON"]
    return engine.recipe(studio, *engine.clones(studio), out, "block-check", options, a.jobs)


if __name__ == "__main__":
    sys.exit(main())
