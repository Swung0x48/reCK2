"""Export the pinned engine into the host's source layout, including the modules below NeMo2."""
import io
import subprocess
import tarfile


def holds(clone, commit):
    return (clone / ".git").exists() and not subprocess.run(
        ["git", "-C", str(clone), "cat-file", "-e", commit + "^{commit}"], stderr=subprocess.DEVNULL
    ).returncode


def export_engine(git, table, given, third_party, dest, log, allocator=False):
    """A table entry overrides a gitlink. Always resolve an explicit input or fail the export."""
    host = given["BallanceMMO"]
    source = "submodule/Ballanced/Source"
    nested = source + "/NeMo2"
    seen = set()
    arithmetic = {}

    def visit(repo, revision, place):
        name, commit = table.get(place, (place, revision))
        candidates = (given.get(name, repo), third_party / name, repo, host / place, third_party / "BallanceMMO" / place)
        clone = next((c for c in candidates if holds(c, commit)), None)
        if clone is None:
            if place in table or any((p / ".git").exists() for p in candidates):
                raise SystemExit(f"{name}: no clone holds {commit} for {place}")
            log.append(f"{place} {commit} NOT-CHECKED-OUT (left out)")
            return
        if place in seen:
            raise SystemExit(f"Two repositories would export to {place}")
        seen.add(place)
        data = git(clone, "archive", "--format=tar", commit)
        with tarfile.open(fileobj=io.BytesIO(data)) as archive:
            files = [f for f in archive if not (f.issym() or f.islnk())]
            options = {"filter": "data"} if hasattr(tarfile, "data_filter") else {}
            archive.extractall(dest / place, members=files, **options)
        log.append(f"{place} {commit}")
        for line in git(clone, "ls-tree", "-r", commit).decode().splitlines():
            meta, path = line.split("\t", 1)
            _, kind, sub = meta.split()
            if kind != "commit":
                continue
            # NeMo2's engine modules sit beside Player in the host's build.
            if place == nested and path.startswith("Source/"):
                child = source + "/" + path[len("Source/"):]
            else:
                child = path if place == "." else place + "/" + path
            if name == "ivp" and path == "third_party/libx87":
                # BallancedHeadless supplies this target once, from VxMath.
                arithmetic[name] = sub
                continue
            if name == "VxMath" and path == "deps/libx87":
                arithmetic[name] = sub
            visit(clone / path, sub, child)

    visit(host, table["."][1], ".")
    if len(arithmetic) != 2 or arithmetic["VxMath"] != arithmetic["ivp"]:
        raise SystemExit(f"VxMath and ivp must use the same libx87 commit: {arithmetic}")
    if allocator:
        visit(given["mimalloc"], None, "submodule/mimalloc")
    missing = set(table) - seen - {"-", "submodule/mimalloc"}
    if missing:
        raise SystemExit("Pinned inputs missing from the submodule tree: " + ", ".join(sorted(missing)))

    # The frozen SDK, reference and census hosts still use the old accessor
    # name. Give them the same definition as physics_RT, without modifying IVP.
    legacy = dest / "BallanceMMOCommon/src/physics/physics_savestate_internal.hpp"
    if legacy.is_file():
        text = legacy.read_bytes()
        start = text.index(b"class IVP_BMMO_State {")
        end = text.index(b"namespace bmmo::physics::savestate", start)
        legacy.write_bytes(text[:start] + b'#include "Snapshot/Access.h"\nusing IVP_BMMO_State = IVP_PhysicsRT_Snapshot;\n\n'
                           + text[end:])
