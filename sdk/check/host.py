"""Check a host tree for script implementation dependencies.

Run once per host checkout and again on an assembled source tree.
--plain BUILD also checks Ninja's actual includes and link commands after a
standalone build. The checker runs outside the build, with no SDK injection.
"""
import argparse
from pathlib import Path
import re
import subprocess


# One existing script snapshot seam, including its declarations. No other
# implementation name is allowed there. The world snapshot has no exception.
SNAPSHOT = {"studio_ck_state.h", "studio_ck_state.cpp", "studio_snapshot.h"}
ADAPTER = {"ck_script_adapter.cpp", "studio_script_adapter.cpp"}
SCRIPT = re.compile(r"reck2::|reck2[/\\]|reck2_|(?:GraphRunner|EngineSnapshots?|OwnHost)\b", re.I)
HELPERS = re.compile(r'^\s*#\s*include\s*[<"](script_edits\.h|host_needs\.h|kept_stores\.h|dump\.hpp|allocator\.h)[">]')
PROVIDER = re.compile(r'(?i)(?:^|[/\\ ="])(?:reck2(?:-sdk)?[/\\]|(?:lib)?reck2[._]|-lreck2\b|hosts[/\\]own[/\\])')


def check_source(file):
    for n, line in enumerate(file.read_text(encoding="utf8", errors="replace").splitlines(), 1):
        code = line.partition("//")[0]
        if file.name in SNAPSHOT and file.parent.name in {"host", "sim"}:
            code = re.sub(r'reck2::own::EngineSnapshots?\b|reck2/own/engine_snapshot\.hpp', '', code)
        if file.name == "snapshot_adapter.hpp":
            code = re.sub(r'reck2/(?:CKSnapshotManager|CKBehaviorRuntime)\.h|RECK2_HOST_API_AVAILABLE', '', code)
        if file.name in ADAPTER:
            code = re.sub(r'reck2/CKBehaviorRuntime\.h|RECK2_HOST_API_(AVAILABLE|VERSION)\b', '', code)
        if file.name == "CMakeLists.txt" or file.suffix == ".cmake":
            code = code.replace("reCK2::HostAPI", "")
        if SCRIPT.search(code) or HELPERS.search(code):
            yield f"{file}:{n}: {line.strip()}"


def check_tree(root):
    # Git checkouts and fresh source exports have the same boundary. Skip
    # third-party sources, but include their patches and the host's exporter.
    suffixes = {".h", ".hpp", ".inl", ".inc", ".cmake", ".diff", ".patch", ".py", ".c", ".cc", ".cpp", ".cxx"}
    for entry in sorted(root.iterdir()):
        if entry.name in {".git", "submodule", "third_party"}:
            continue
        for file in entry.rglob("*") if entry.is_dir() else [entry]:
            if file.name == "CMakeLists.txt" or file.suffix in suffixes:
                if file.is_file():
                    yield from check_source(file)


def check_build(build):
    for query in ("commands", "deps"):
        lines = subprocess.check_output(["ninja", "-C", str(build), "-t", query], text=True, errors="replace")
        if not lines.strip():
            raise SystemExit(f"Empty build evidence: {query}")
        for line in lines.splitlines():
            if PROVIDER.search(line) or "CKBehaviorRuntime.h" in line:
                yield line.strip()


def main():
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument("source", type=Path)
    p.add_argument("--plain", type=Path)
    args = p.parse_args()
    if not any((args.source / d).is_dir() for d in ("BallanceMMOServer/sim", "engine/host")):
        p.error("Expected a host source tree")
    problems = list(check_tree(args.source))
    if args.plain:
        problems.extend(check_build(args.plain))
    for problem in problems:
        print(problem)
    print(f"{len(problems)} host dependencies to resolve")
    return int(bool(problems))


if __name__ == "__main__":
    raise SystemExit(main())
