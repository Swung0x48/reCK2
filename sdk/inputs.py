"""The host pair and library revisions used by every engine configuration."""
import io
import subprocess
import tarfile
from pathlib import Path
from typing import NamedTuple

TABLE = Path(__file__).with_name("inputs.txt")


class Input(NamedTuple):
    name: str
    repository: str
    commit: str
    place: str


INPUTS = [Input(*line.split()) for line in TABLE.read_text(encoding="utf-8").splitlines() if not line.startswith("#")]
COMMIT = {i.name: i.commit for i in INPUTS}


def export_studio(studio, dest):
    commit = COMMIT["BallanceTASStudio"]
    tar = subprocess.run(["git", "-c", "core.autocrlf=false", "-C", str(studio), "archive", commit, "engine", "proto"],
                         check=True, capture_output=True).stdout
    with tarfile.open(fileobj=io.BytesIO(tar)) as t:
        # macOS's own Python 3.9 has no filters. The archive is git's own.
        t.extractall(dest, **({"filter": "data"} if hasattr(tarfile, "data_filter") else {}))
