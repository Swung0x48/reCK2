---
name: reck2-tools
description: What each small program under tools/ in reCK2 is for and how to call it: the batch player's options, reck2_aot, ck_load, ck_graphs, block-check, reck2-dump, the oracle trace tools, the stencil generator, the x87 checker. Use when choosing a tool for a check or a measurement, or when reading a gate row and needing to reproduce it by hand.
---

# The tools

All of them are built by the repository's CMake; those marked *engine* need the engine's sources and are built through
`sdk/engine.py --target NAME` (or `sdk/engine.cmake` in an engine's own build).

## The batch player (*engine*; target `BallanceMMOSimTool`)

The only host so far, and the program every comparison runs. A replay of one record:

```
BallanceMMOSimTool --studio-host --batch --tas RECORD.raw --level N --root GAME --out OUT --needs replay --kernels --modules DIR
```

| Option | For |
|---|---|
| `--needs SET` | what the host needs: `client`, `timeline`, `simulation`, `replay`, or needs joined by `+`, or `nothing`; without it everything |
| `--modules DIR` (repeatable) | a folder of script libraries; default `CompiledBehaviors` beside the program |
| `--interpret` | scripts without a library are allowed: stitched first, interpreted where that is impossible |
| `--interpret-only` | the interpreter only |
| `--modules-late DIR`, `--modules-at TICK DIR` | hand a folder in when scripts wait / at an engine tick |
| `--print-modules DIR` | print the scripts' C++ there (a debugging aid; libraries are made by `reck2_aot --game`) |
| `--file-store DIR` | keep the game's files unpacked there |
| `--hull-store DIR`, `--no-hull-store` | the collision hulls' pack (`reck2-hulls` beside the program by default) |
| `--kernels`, `--no-kernels`, `--kernels-check N` | block kernels on/off; compare every N-th kernel call with the block's own function |
| `--leave-every N`, `--edit-every N`, `--fault-every N` | force leaving compiled code, editing a script, a fault in a block: for checks |
| `--script-profile total\|scripts\|runs` | time in scripts as one sum, per script, or execution counts per behavior |
| `--pair LEVEL RAW`, `--pair-menu` | one thread, two worlds in turn. Compare each output with a separate solo run. The second movie writes OUT/pair. See hosts/README.md |
| `--at-once ROUNDS`, `--with LEVEL RAW` (repeatable) | one thread per movie, ROUNDS times. World N writes OUT/N. See hosts/README.md |
| `--trace` | write the trace file (not written otherwise) |
| `--dump-objects`, `--activity-log` | full object state at fixed points; which scripts ran in which frame |
| `--end-after-flush` | end the process as soon as the outputs are written; without it the engine is taken down first |

Outputs in `OUT`: `done.json` (frames, `trace_hash`, `load_seconds`, `reset_seconds`, `host_seconds`, `allocator`),
`events.bin`, `level.bin`, `scripts.json` (libraries taken, scripts missing and why), `script_profile.json`.

The player's generic interpreter looks up stack targets by index. For a regular graph refused for size,
it checks graph inputs and notified child outputs, then reads the existing active words. Shared graphs and
unusual wiring retain the general entry scan. Bulk changes such as a restore require a fresh look at outputs.
Delay countdowns still use the ordinary walk. Use `--interpret-only` to exercise the interpreter.

## `reck2_aot` (*engine*)

The compiler of script libraries. `--game ROOT OUT --needs ...` from the game's files; `--compile PRINTED FOLDER`
for printed sources; `--manifest LIBRARY` rewrites a manifest. See the skill `reck2-script-libraries`.

## `ck_load` (*engine*)

Loads files as the game does, runs no frame, and writes everything the CK API shows afterwards.

```
ck_load ROOT OUT FILE... [reset|copy|unload|cut|make|sort|old|old-values|save|frames|snapshot]...
```

The first file is the composition, the others are loaded into its level; the steps happen in the order written,
between the files. Built once with reCK2's classes and once with `--reference` (CK2's own), the two dumps must be
equal: that is how the script classes are checked against the other implementation (`docs/spec/load-dump.md`,
`tools/ck-load/dumps.py`). It exits 1 if a class list is not in creation order.

## `ck_graphs` (*engine*)

Builds the small graphs of `tests/data/ck_graphs.txt` in a real engine, runs them frame by frame and prints what
happened; the expected output is `tests/data/ck_graphs.expected`.

```
ck_graphs TABLE [CASE] [--pair] [--kernels] [--check] [--leave] [--stitch] [--modules DIR] [--print-modules DIR]
```

CK2 runs the table with its interpreter. In the reCK2 build, `--check --kernels` also compares live tables with fresh ones after each frame.

For a new scheduling case, add the graph to the table, run it against the reference engine for the expected
text, then against reCK2 in every mode (`docs/spec/ck-graphs.md`).

## `block-check` (*engine*)

Each block kernel against its building block's own function on made-up, awkward inputs: after the call the objects
must hold the same in both. Run it after touching a kernel, the block table or a stand-in.

## `reck2-dump`

`reck2-dump [--lean] FILE`: the text of a program module's binary form and its hash; with `--lean` the lean code of
every root graph (`docs/spec/lean-code.md` section 9). For reading what the compiler made of a script.

## The oracle trace: `tools/oracle`, `reck2-oracle-replay`, `reck2-proto-check`

- `tools/oracle/apply_oracle_trace.py` copies a diagnostic recorder into a reference CK2 source tree; that engine then
  writes, for every execution of every root script, what changed and what each block call did
  (`docs/spec/oracle-trace.md`).
- `reck2-oracle-replay [--reference | --check] [--kernels] [--leave-every N] [--compare-every N] TRACE` replays such
  a trace through reCK2's executor and compares.
- `reck2-proto-check TRACE` compares every block instance in a trace with a new instance built from the block's
  prototype.

These were the first proof of the executor. Records played in the batch player are the everyday check now; the
replay is still the tool for "which execution first differs".

## `tools/stencils/make.py`

```
python tools/stencils/make.py --program reck2-stencils --sources DIR [--toolchain FILE] [--clang DIR] [--work DIR] [--check]
```

Makes one platform's stencil table for the JIT, or with `--check` compares it with the committed one. `--sources` is
what `sdk/engine.py ... --sources` exported; no engine is built. See `reck2-stencil-tables`.

## `tools/x87-kernels` (`x87_vendors`)

The processor's x87 instructions against the software model (libx87), bit for bit, for every precision and rounding
mode. GCC or Clang on x86-64. For checking a new processor or a new libx87 (`docs/measurements/x87-vendors.md`).

## `sdk/` scripts

`sdk/engine.py` (build an engine target, including the CK2 player with
`--reference --target BallanceMMOSimTool` or the counting player with `--census`),
`sdk/check/` (the script classes compile against the CK SDK as CK2's own would).
