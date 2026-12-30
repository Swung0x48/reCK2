"""Pinned engine inputs. Export the frozen reference recipe with --studio and --out."""
import argparse
import io
import os
import shutil
import subprocess
import tarfile
from pathlib import Path
from typing import NamedTuple

TABLE = Path(__file__).with_name("inputs.txt")
HOSTS = TABLE.parents[1] / "hosts"


class Input(NamedTuple):
    name: str
    repository: str
    commit: str
    place: str


ROWS = [Input(*line.split()) for line in TABLE.read_text(encoding="utf-8").splitlines() if not line.startswith("#")]
COMMIT = {i.name: i.commit for i in ROWS}
INPUTS = [i for i in ROWS if i.place != "-" or i.name == "BallanceTASStudio"]


def for_build(variant=""):
    """Use one host pair with the same library inputs in each build."""
    if not variant:
        return INPUTS
    hosts = {"BallanceTASStudio": COMMIT[variant + "Studio"], "BallanceMMO": COMMIT[variant + "MMO"]}
    return [i._replace(commit=hosts[i.name]) if i.name in hosts else i for i in INPUTS]


def export_studio(studio, dest, pins, *paths):
    commit = next(i.commit for i in pins if i.name == "BallanceTASStudio")
    tar = subprocess.run(["git", "-c", "core.autocrlf=false", "-C", str(studio), "archive", commit, "engine", "proto", *paths],
                         check=True, capture_output=True).stdout
    with tarfile.open(fileobj=io.BytesIO(tar)) as t:
        # macOS's own Python 3.9 has no filters. The archive is git's own.
        t.extractall(dest, **({"filter": "data"} if hasattr(tarfile, "data_filter") else {}))


def export_reference(studio, dest, census=False):
    """Stage the frozen Studio recipe with the current library pins and reference host sources."""
    if (dest / "engine").exists():
        raise SystemExit(f"{dest}/engine already exists. Choose a new export folder.")
    pins = for_build("Census" if census else "Reference")
    export_studio(studio, dest, pins, ":(exclude)engine/host/script_notify_stats.*")
    # Both pinned Studio hosts embed the old executor. The deletion hunks are
    # shared even where the census host has extra lines immediately beside them.
    reference = TABLE.with_name("reference")
    subprocess.run(["git", "apply", "--unidiff-zero", str(reference / "studio.diff")],
                   cwd=dest, env=dict(os.environ, GIT_CEILING_DIRECTORIES=str(dest.resolve().parent)), check=True)
    engine = dest / "engine"
    table = "".join(" ".join(i) + "\n" for i in pins)
    (engine / "build/inputs.txt").write_bytes(table.encode())
    shutil.copy2(TABLE.with_name("resolved.py"), engine / "build")
    for patch in (HOSTS / "ck2").glob("*.diff"):
        shutil.copy2(patch, engine / "patches/common")
    shutil.copy2(reference / "mmo.diff", engine / "patches/common/0099-reference-build.diff")
    sources = ["hosts/unwatched/unwatched_blocks.*", "hosts/unwatched/PhysicsHullStore.h", "hosts/image/ck_script_image.*",
               "src/image/script_image.cpp", "include/reck2/image/script_image.hpp"]
    if census:
        shutil.copy2(HOSTS / "own/census/engine.diff", engine / "patches/common")
        sources += ["tools/ck-load/dump.*", "tools/ck-load/links_ck2.cpp"]
    for pattern in sources:
        for file in HOSTS.parent.glob(pattern):
            shutil.copy2(file, engine / "host")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--studio", type=Path, required=True)
    parser.add_argument("--out", type=Path, required=True)
    parser.add_argument("--census", action="store_true")
    args = parser.parse_args()
    export_reference(args.studio, args.out, args.census)
