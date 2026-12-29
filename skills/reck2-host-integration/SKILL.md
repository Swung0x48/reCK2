---
name: reck2-host-integration
description: How a host program (game server, TAS tool, client) takes reCK2 in: the build wiring, the start-up order, script libraries and the fallback, the "scripts wait" status of a tick, the stores a host may give, and what a host must not assume. Use when embedding reCK2 or changing how a host starts and ticks the engine.
---

# Taking reCK2 into a host

## What reCK2 is to a host

reCK2 is not an engine of its own. It is another implementation of the **script side of the CK API**: behaviors,
links, IOs, parameters, the behavior manager and what runs them. Everything else (objects, scenes, rendering,
physics, plugins, file loading) stays the CK2 the host already builds. A host keeps calling the CK API it called
before: make a context, load files, call `CKContext::Process` once a frame.

The engine supplies an interpreter when the host installs no runner.
For a new integration use only CK calls and the optional public header
`reck2/CKBehaviorRuntime.h` in one adapter. See [runtime detection](../../docs/host-runtime.md).
Check the feature bits before requesting any extension. A null service leaves ordinary gameplay available.

The remaining setup describes the existing batch player's internal integration.
It still owns the compiled execution path. Those implementation types are not part of the adapter API.

The batch player uses the `reck2` branches of BallanceMMO and BallanceTASStudio pinned in `sdk/inputs.txt`.
Read `Host::load` in Studio's `engine/host/studio_host.cpp` alongside `hosts/own/host_needs.*` and `hosts/own/script_edits.*`.

## Build wiring

- `sdk/engine.cmake` joins reCK2 to the engine's own CMake build (it is given to the configure step as
  `CMAKE_PROJECT_<name>_INCLUDE`). It swaps the script classes' sources of `CK2Static` for reCK2's
  (`RECK2_OWN_CLASSES`, on by default) and adds reCK2's library. The engine's sources are not edited for it.
- `sdk/engine.py` does the whole thing for the headless engine: gathers every outside source at the commit named in
  `sdk/inputs.txt`, applies the library patches in `sdk/patches/order.txt`, configures, builds one target.
  `python sdk/engine.py --studio <checkout> --out DIR --target BallanceMMOSimTool` (`--x86` for 32-bit, `--allocator
  system|mimalloc`, `--reference` for the same world with CK2's own script classes).
- `third_party/libx87` is a git submodule: `git submodule update --init` after cloning or switching.
- The allocator is the **host program's** choice, not the engine's: `RECK2_ALLOCATOR=mimalloc|system`
  (`sdk/allocator.cmake`); only `new`/`delete` are replaced.

## Start-up order

In this order (the comments in `include/reck2/blocks/changes.hpp` and `shelf.hpp` are the authority):

1. Make the context as usual.
2. Fill the table of changes: `reck2::blocks::Changes`. The host's own edits of scripts are added to it
   (`hosts/own/script_edits.h`: `script_edits::add`, then `changes.choose(name, bool)` for the optional ones).
3. Declare what the host needs of the game: `host_needs::declare(context, needs, changes, say)`. Four needs: picture,
   sound, camera, the shared random sequence. What they do not keep is left out by passes added to the table; an
   inconsistent set is completed in one place with the reason. Once per context, before the first file, no way back.
4. Optional stores, each a folder the host names (the engine picks none):
   hulls (`SetHullStore`), unpacked game files (`CKPathManager::SetUnpackedFiles`).
5. Make the runner: `reck2::blocks::make_runner(context, kernels, use_kernels)`, then
   `runner->use_passes(changes)` **before the first script is read**. A non-empty string is an error to stop on.
6. Load the composition. Then `changes.composition_loaded(context, file)`; after every later file
   `changes.file_loaded(context)`; once before a level is asked for `changes.before_level(context)`.
7. Make the shelf **after** the composition is loaded (its libraries' head names the changes that were applied):
   `reck2::blocks::Shelf(runner, host_needs::text(needs), fallback)`. `fallback` has no default.
8. `shelf.add(folder)` for each folder of script libraries (absolute paths; libraries lie directly in it).
9. Tick.

## Scripts without compiled code

`Shelf::Fallback` says what such a script runs by:

| Value | Meaning |
|---|---|
| `Stitch` | machine code put together at run time from stencils; interpreted only where stitching is impossible |
| `Interpret` | the interpreter only (the oracle; what checks and debugging want) |
| `Ask` | nothing yet: the script waits and the host is told |

With `Ask`, `CKContext::Process` returns `CKERR_SCRIPTSWAIT` **before it does anything** in that tick: no manager's
pre-process, no script, no clock. This happens at the first tick and in the middle of a run alike (a level brings a
script, an object with a script is made, a script is edited). Nothing calls back into the host and the process is not
stopped. The host then reads `shelf.missing()` (name, structure key, reason, whether it waits) and does one of:

- `shelf.stitch()` or `shelf.interpret()`: that name and structure runs so from now on;
- `shelf.add(folder)` with a library that has it (for instance one just compiled); the same call swaps in scripts that
  already run interpreted, from the next tick;
- nothing more: it ends the run.

Calling `Process` again without choosing gives the same status. A host that calls
`CKBehaviorManager::Execute` itself instead of `Process` must call `CKBehaviorManager::ScriptsReady()` first, or it is
never held and late libraries are never swapped in.

To compile what is missing: `shelf.print_to(folder)`, call `Process` once more (it still waits, and has now printed
exactly the waiting scripts with their head), `shelf.print_to({})`, then `reck2_aot --compile` on that folder. When
and on which thread that compiler runs is the host's business; the engine starts no thread.

## What a host must know

- **Results.** With the same needs and the same edits a run gives the same results whichever way its scripts run
  (library, stitched, interpreted). Needs that leave things out (`nothing` = replay) promise the result, not every
  byte of a trace that records cameras.
- **Libraries belong to one engine build.** A library made for another build, other needs, other edits or passes is
  refused at `add`, with the line that differs (`shelf.libraries()[i].refused`). Rebuild libraries when the engine is
  rebuilt from changed sources.
- **Scripts that only wait are not visited** (`include/reck2/own/sleepers.hpp`). CK's execution statistics count
  fewer executions. A raw pointer kept to a countdown parameter reads an old number while its script sleeps.
- **The object list.** A host that swaps elements of the behavior manager's object list in place (same buffer, same
  length) must call `CKBehaviorManager::SortObjects` so the engine notices.
- **Edits at run time are caught, not forbidden.** A script whose structure changes leaves compiled code and is looked
  up again; under `Ask` the host hears of it at the next tick boundary.
- **No threads.** The engine starts none. Many instances in one process are expected; state belongs to a context or a
  runner, not to the process (the one exception is the program's `new`/`delete`).
- **Several headless worlds.** One game directory. Register plugins before the first world runs. Only one host call
  at a time, including creation and destruction. Close between turns in either order, shut down after the last
  context. Do not run worlds concurrently. Use `const auto turn = engine.enter();` around direct calls through
  the context or physics manager. The host must finish the turn before a handoff or close. A turn restores
  the caller's x87 selection even on error. See the batch checks in `hosts/README.md`.
- **Ending.** Take the engine down the ordinary way; libraries are CK plugins and are unloaded with it.
- **Not there yet** (needed by a multiplayer host, see `docs/notes/host-script-edits.md` sections 5 and 6): a host
  intercepting a script's activation, a host running chosen scripts itself in a given order, switching edits on live
  scripts and back, restoring a chosen part of the script state, a portable state record between builds.

## Checking an integration

Run the same records with `Fallback::Interpret` and with libraries and compare outputs; then with forced leaves and
edits if the host has such switches (the batch player: `--leave-every N`, `--edit-every N`, `--fault-every N`). The
gate tools that do this for the batch player are not in the repository; `docs/impl/own-player-gate.md` describes the
rows.
