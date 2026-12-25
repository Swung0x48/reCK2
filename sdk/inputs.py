"""The table of the outside inputs, inputs.txt.

    python sdk/inputs.py      after a change of it: writes its copy in the reference player's patch anew
"""
from pathlib import Path
from typing import NamedTuple

TABLE = Path(__file__).with_name("inputs.txt")
PATCH = TABLE.parents[1] / "hosts/tas-studio/0015-inputs.diff"  # the copy is the new file it ends with


class Input(NamedTuple):
    name: str
    repository: str
    commit: str
    place: str


INPUTS = [Input(*line.split()) for line in TABLE.read_text(encoding="utf-8").splitlines() if not line.startswith("#")]
COMMIT = {i.name: i.commit for i in INPUTS}


def patch():
    """PATCH as it is, and as it is to be."""
    text = PATCH.read_text(encoding="utf-8")
    lines = TABLE.read_text(encoding="utf-8").splitlines()
    head = text[:text.index("diff --git a/engine/build/inputs.txt ")]
    return text, (f"{head}diff --git a/engine/build/inputs.txt b/engine/build/inputs.txt\nnew file mode 100644\n"
                  f"--- /dev/null\n+++ b/engine/build/inputs.txt\n@@ -0,0 +1,{len(lines)} @@\n"
                  + "".join(f"+{line}\n" for line in lines))


if __name__ == "__main__":
    PATCH.write_text(patch()[1], encoding="utf-8", newline="\n")
