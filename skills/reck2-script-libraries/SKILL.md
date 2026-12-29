---
name: reck2-script-libraries
description: Making, shipping and debugging reCK2's compiled script libraries: the static compiler reck2_aot --game, where libraries are written and where a host reads them, the manifest, the registered edits and passes, the run-time JIT (stencils) and when its tables must be remade. Use when a script runs interpreted unexpectedly, a library is refused, or libraries must be produced for a host.
---

# Script libraries

## The three ways a script runs

| Way | From | When |
|---|---|---|
| compiled library | printed C++ compiled ahead of time; a CK plugin | a library the host gave has this script's structure |
| stitched | stencils copied and patched at run time (copy-and-patch) | no library has it, the host allows a fallback, the platform has a stencil table |
| interpreted | the lean code's body | always possible; the oracle |

All three read and write the same state and give the same results. Stitched code runs at about the library's speed;
a library saves the few milliseconds of stitching at start and gives a fixed cold start. A server wants libraries; a
player's machine, which has no compiler, relies on stitching. They coexist: library first, then stitch, then
interpret.

## Making libraries: `reck2_aot --game`

```
reck2_aot --game ROOT OUT --needs SET[,SET]... [--map FILE]... [--edits NAME[,NAME]...] [--counted] [--jobs N] [--compiler COMPILER]
```

- `ROOT`: the game's folder (`base.cmo`, `3D Entities`). The tool loads the composition and every entity file as the
  player does, runs the table of changes, plays **no frame**, prints every distinct script structure as C++ and
  compiles it. It needs a C++ compiler on the machine (MSVC in its environment on Windows; GCC or Clang elsewhere).
- `--needs`: as the player's `--needs`: needs joined by `+` (`camera+random`), the word `nothing`, or a name
  (`client`, `timeline`, `simulation`, `replay`). One library per set.
- `--edits`: the host's edits of scripts, all of them; `none` for none. Without the option: `player-hotfixes` and
  `explosion-random`. **A host that replays a TAS also makes `tas-legacy`**: say
  `--edits player-hotfixes,explosion-random,tas-legacy` or the player refuses the library.
- `--map`: a level file that is not the game's; its scripts go into the same libraries.
- On Windows, both `--game` and `--compile` accept `--compiler PATH/clang-cl.exe` in the MSVC environment.
  The driver gets `/clang:-O2` for scripts and registration. Omitting the option keeps the build's compiler.
- Output: `OUT/<set>/Assembly-base.cmo.dll` (`.so`, `.dylib`) and `Assembly-base.cmo.dll.manifest`; the printed
  sources stay in `OUT/printed/<set>`.

Other modes: `reck2_aot --compile PRINTED FOLDER [PRINTED FOLDER]... [--of FILE | --each] [--jobs N]` compiles sources a running
engine printed; `reck2_aot --manifest LIBRARY` writes a library's manifest anew from what the library says itself.

## Where libraries lie

Two different things:

- **The compiler's output**: one subfolder per set of needs under `OUT`.
- **A host's place of use**: the host knows its set; the folder it gives the engine (the batch player: `--modules DIR`,
  default `CompiledBehaviors` beside the program) holds that one set's libraries **directly**. The engine looks only
  directly in the folders it is given and never forms a path from needs.

## The manifest and the head

The manifest is a text copy of the library's own head for tools that must not load the library:

```
reck2-library 2
engine <build name>
options <the compile options that change results>
needs nothing
edits player-hotfixes(language 1 skip-opening), explosion-random, tas-legacy
passes Volume Control(nop), ..., Sound_Manager(left-out), ...
sha256 <of the library file>
script <name> <structure key ...>
```

The engine trusts the library's own head, not the manifest. A library is refused when format, engine, options, needs,
edits or passes differ; the reason names the line.

## Why a script runs interpreted

An empty root with no children, links or stack targets runs interpreted when no library has it, even under
`Ask`. It has no missing entry. Adding work to it in an edit restores ordinary lookup.

Ask the shelf (`Shelf::missing()`; the batch player writes `OUT/scripts.json` and log lines):

- **No library has its structure.** It exists only at run time: a copy made in play (a copy's link order depends on
  object numbers, so its key can differ from the original's), a map's or a mod's own script, a script edited in play.
  Under `Fallback::Stitch` it is stitched; under `Ask` the host is told.
- **The library was made with other edits or needs.** Then the whole library was refused: read the reason.
- **It cannot be printed.** A graph with a link to a block outside every graph, more than 64 children, or another
  rare shape (`docs/spec/lean-code.md` 8.3). It always runs interpreted.
- **It was not at rest** when an execution began (a child's output already on), or it was left in the middle: that
  execution finishes interpreted and the next one is native again. A handful per run is normal.

## Edits and passes

What a host changes of the scripts once is a row of one table (`include/reck2/blocks/changes.hpp`) that the compiler
and the host both run:

- **Edit**: on the graph, with the CK API (when: after the composition, after every file, before a level).
- **StandIn** / **LeaveOut**: passes from the graph to lean code; the graph stays as the file has it. The host's needs
  are such passes (`hosts/own/host_needs.cpp`); the engine's own switches (no picture or sound contents, and so on)
  stay host settings.
- A host cannot switch off half a profile; `choose(name, bool)` works on edits only.

A new host edit belongs in that table, registered by the host and named with `--edits` to the compiler. Background and
the classification of a multiplayer host's edits: `docs/notes/host-script-edits.md`.

## The JIT's stencil tables

`src/blocks/stencils/*.inc` are **generated and committed**: `windows-x64`, `linux-x64`, `windows-x86`,
`macos-arm64`, `android-arm64`, `linux-arm64`. The engine's ordinary build needs no Clang. They are made by `tools/stencils/make.py` from the same
texts the printer uses (`--check` compares with the committed file; only the same Clang gives the same bytes).

**A table carries the engine's build name. Whenever a public header of the engine or a block's source changes, that
name changes and every table must be remade** (`reck2-stencil-tables`), or every script falls back to the interpreter (results stay right,
speed is lost; the batch player's gate rows with `+s` catch it, the library tests cannot). CI compares only a hash of
the stencil source, not the bytes.

A block form without a stencil is not an error: that block runs by an ordinary call, the rest of the script is
stitched, and the log counts it. To add the form, put its line (from the player's log or the `sites.txt` beside
printed scripts) into `src/blocks/stencils/sites.txt` (`sites-x86.txt` if only 32-bit has it) and remake.

Design and measurements: `docs/notes/jit-design.md`.
