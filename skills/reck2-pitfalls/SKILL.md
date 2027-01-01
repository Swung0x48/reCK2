---
name: reck2-pitfalls
description: The traps and standing rules of the reCK2 repository: what must be remade when the engine's name changes, equality rules, the fixed reference outputs, outside inputs and their pins, no helper threads, no new globals, privacy of a public repository, and what the checks do not cover. Use before changing the engine, its inputs or a host, and when a check fails for no visible reason.
---

# Pitfalls and rules

## When something fails "for no reason"

| Symptom | Usual cause |
|---|---|
| every library refused: "engine" line differs | the engine was rebuilt from changed sources; remake the libraries |
| every script interpreted although stitching is allowed; gate rows with `+s` fail | the engine's name changed (a public header or a block source changed) and the stencil tables in `src/blocks/stencils` were not remade (`tools/stencils/make.py`); or the engine is built with other compile options than the tables were made for: `Missing::not_stitched` and the player's log say which |
| a library refused: "edits" line differs | it was compiled without the host's edits (`reck2_aot --game --edits ...`; a TAS host makes `tas-legacy` too) |
| a library refused: "needs" line differs | the host was given another set's folder |
| the run stops with "a script has no printed code" | no fallback was allowed and a script exists only at run time; allow one, or hand a folder in |
| one script interpreted on level 9 | the copy of `PC_TwoFlames_MF Script` made in play: known, exists only at run time |
| a changed host pin or library patch has no effect, and the build says it is fine | `sdk/engine.py` keeps the sources that lie in `--out` from an earlier run; give it a new folder |
| a build fails after `git pull`: libx87 folder empty | `git submodule update --init` |
| outputs differ only in a trace's camera fields | another compiler version than the references' was used; compare runs of one build with each other |
| Linux and Windows differ in particles or music under `client` | not a platform difference: that state is not repeatable between two runs of one program yet |

## Equality

- The measure is **results**: the outputs of the reference records. Internal CK state need not match the other
  implementation, except where a host can see it through the CK API.
- With one set of needs and one set of edits, every way of running scripts must give the same results. `replay`
  (`nothing`) promises the result, not every byte.
- Keep the **reference outputs** fixed. Both players use the host commits in `sdk/inputs.txt`.
  The CK2 reference uses its own script classes and the reference patches in `sdk/patches/order.txt`.
  Check the outputs and counts when moving either host. Keep its `--needs`
  (`client`, `timeline`, `replay`).
- A changed expectation is changed in one named place and said aloud, never by leaving a field out quietly.
- The fixed records do not reach every path: about a third of the JIT's holes are never executed by them, and a
  random test of large graphs found a bug they never showed. Add a constructed case rather than trusting green rows.

## Outside inputs

- Every outside source is named once, with its commit, in `sdk/inputs.txt`.
  Nothing of the engine is copied into the repository.
- The direction is upstream's latest: a fix in an outside source is one small commit fit to be proposed upstream,
  carried on a fork branch until merged. A commit named in `sdk/inputs.txt` must be pushed before the repository is.
- A new library needs the owner's yes, a pin, its license checked, and a line in the README's acknowledgments in the
  same commit.
- After moving a pin, check the module kit and stencil tables. The engine name depends on source content.
- Blocks ask for a value's address through the handles of `CKLent.h`. Merging upstream into CKBuildingBlocks or physics_RT,
  take upstream's version of the lines that conflict over it, then run `python tools/lent-addresses/convert.py FOLDER`. It
  converts the usual forms and leaves the rest, which the compiler then refuses, since the raw calls are hidden from
  blocks. Repair those by hand and say so in a comment; the lines marked `by hand` in the old version show how.

## Design rules that are easy to break

- **No helper threads, ever.** Real use runs many engine instances that fill every core; only less CPU time counts.
  Judge start-up, load and frames by CPU time. When to spend compile time is the host's decision.
- **No new globals.** State belongs to a context, a runner or a manager; several rooms live in one process. (Recorded
  exception: the program's `new`/`delete`.)
- **No per-frame scans** of scripts or objects. A check belongs where a thing is first looked up or changed.
- **Per-item rules go into a table row plus a named function**, not into an inline exception.
- **No guards for a few milliseconds.** A mechanism that needs "if this turns out wrong, start again" was declined
  twice (a snapshot of the whole engine at start; leaving out the menu's never-run scripts). Do not bring them back
  as speed measures.
- **Compile and execute are separate.** No compiler runs inside the engine; a player's machine needs none.
- Generated C++ uses named constants, not magic numbers.
- After each file load, scans look at new objects only; they rely on class lists being in creation order
  (`CKNewObjects.h`), which `ck_load` checks.

## What the processor must have

The whole program is compiled for the baseline of its CPU. Newer instructions are in it, but each is chosen at run
time by asking the processor, so none is required.

| Part | Compiled for | Newer instructions inside | How they are chosen |
|---|---|---|---|
| the engine, reCK2, the built-in stencils (x64) | baseline x86-64: SSE2 | none | |
| a stencil table of the host's own | baseline, or more | what its `features` say, never FMA | the engine asks the processor before it takes the table, else it takes the built-in one |
| the same, 32-bit | SSE2 (`/arch:SSE2`, `-march=pentium4`) | none | a CPU without SSE2 cannot run it |
| the physics' x87 fast path (ivp) | baseline | **AVX2 and FMA**, by function attribute | asked of the processor at start; without them a slower path gives the same numbers |
| VxMath's pixel conversions | baseline | SSSE3, AVX2, one source file each | asked of the processor; integers only |
| libx87's certificates | baseline | the two-lane functions use FMA only if the build turns it on, which ours does not; the scalar product calls the C library's `fma()` always (VxMath's matrix inverse goes through it) | compile time; `fma()` is the C library's own, in software where the processor has none |
| arm64 | the baseline of arm64, which always has a fused multiply-add | NEON | always there |

Why the baseline is pinned and not left to the compiler:

- A compiler that may use FMA fuses `a * b + c` into one rounding wherever it likes, and the last bit changes. A
  server built that way once left every client within seconds.
- So contraction is off everywhere (`-ffp-contract=off`, `/fp:precise`), and x64 is pinned to the baseline
  (`-march=x86-64`) so that no compiler default brings FMA in.

Where FMA **is** used it is written by hand and on purpose: the physics uses it to get the exact rest of a product,
which proves that a `double` result equals the x87 one. That is the opposite of a compiler's contraction: the result
does not depend on whether the processor has FMA, only the speed does.

Consequences:

- Do not add `-march=native`, `/arch:AVX2` or the like to make something faster. Integer and memory code may gain;
  anything that changes the order or the rounding of floating-point operations breaks equality.
- A source search for compiler options does not find these instructions: they are requested per function in the
  source (`target("avx2,fma")`) or per file in CMake.
- Code compiled for the baseline and code that uses AVX run side by side in one process. A small slowdown of what
  runs right after the physics has been seen and not explained; measure before blaming a change of yours.
- The slower path can be forced on a machine that has AVX2 and FMA: the environment variable `IVP_X87_PORTABLE`
  (any value, read once at start, x64 only). The gates' row `portable` plays the records that way and compares.
- Not checked by anything: a run on a processor, or an emulator of one, that really lacks AVX2 or FMA. Forcing the path
  proves its results, not that no newer instruction is executed elsewhere. `IVP_X87_PORTABLE` also does not reach the
  C library's `fma()` in VxMath's inverse.
- 32-bit builds have the certificates off altogether: only the 80-bit model runs there.

## Speed claims

- Small differences are not judged on a development machine. The comparison with the other native player is by
  `load / reset / host` and the whole process, same rounds, interleaved.
- The player's build type holds inlining back by default on MSVC; the engine's recipe sets full inlining. If a
  timing looks 5-10 % worse than expected, look at the compile lines first.
- A harness can bias one side: a log file opened write-through once cost one player 30 ms per run and the other
  nothing. Check what the harness does to the program's output.

## A public repository

Nothing private goes in: no user names, e-mail, hosts, addresses, key names, player ids, local paths, record file
names, trace excerpts or hashes of the original game's outputs. Traces and outputs of original binaries stay outside.
The original engine binaries are local inputs only and never enter the repository. Code from GPL projects is read
for facts and methods only; nothing is copied or translated.

## What is not covered yet

- The 32-bit, macOS, Android and arm64 Linux players are not in an automatic gate; their equality was shown by scripted runs.
- CI does not compare the stencil tables' bytes.
- No Linux table for 32-bit x86: scripts are interpreted there. `linux-arm64` is for glibc, `android-arm64` for bionic.
- Android: a program without Java (started by `adb shell`) dies in SDL's functions that ask the app for a folder. Ask
  `SDL_GetAndroidJNIEnv()` first (patch 0133). Link the C++ library statically, or exceptions through stitched code are
  not found. Keep x18 free.
- A second host. What a multiplayer host needs beyond today is listed in `docs/notes/host-script-edits.md`.
