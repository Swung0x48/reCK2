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

The context owns the executor, kernels and compiled libraries. The host owns its game edits.
Keep the existing Studio snapshot seam separate.

The batch player uses the `reck2` branches of BallanceMMO and BallanceTASStudio pinned in `sdk/inputs.txt`.
Read `Host::load` in Studio's `engine/host/studio_host.cpp` alongside BallanceMMO's `sim/ck_script_adapter.cpp`.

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

1. Make the context and set the desired CK profile.
2. Set optional hull and unpacked file stores through the usual CK interfaces.
3. Complete the four needs in `host_needs::complete` and select the game edits.
4. Choose kernels, libraries and the fallback before loading.
5. Call `host_needs::attach`. The engine owns the file handler. It submits the pass table through
   `CKBehaviorRuntimeManager::Configure`. Stop on a rejected table.
6. The load handler applies graph edits and calls `FileReady` after the composition and each file.
   Call `before_level` before asking for a level.
7. Pass absolute UTF-8 directories to `PrintTo` and `AddDirectory` before the first tick.
8. Drive the game with `CKContext::Process`.

## Scripts without compiled code

| Fallback | What runs |
|---|---|
| `CKBR_STITCH_MISSING` | Stitched code where possible, interpreter otherwise |
| `CKBR_INTERPRET` | Interpreter |
| `CKBR_ASK_HOST` | Wait for a decision from the host |

With `CKBR_ASK`, compare the result of `Process` to the advertised `waitStatus`.
Nothing in that frame has run. Read `Visit(CKBR_MISSING, ...)` and look for `CKBR_WAITING`.
Supply more directories, call `ResolveWaiting` with interpretation or stitching, or stop.
Retry only `Process`. Do not repeat the inputs or the host's level request.
A directory may arrive later and replace interpreted code on the next tick.

To print missing scripts, call `PrintTo` with an absolute directory and retry `Process`.
It waits again after printing. End printing with `PrintTo(nullptr)`.
Use `reck2_aot --compile` separately. The engine starts no thread.

## What a host must know

- **Results.** With the same needs and the same edits a run gives the same results whichever way its scripts run
  (library, stitched, interpreted). Needs that leave things out (`nothing` = replay) promise the result, not every
  byte of a trace that records cameras.
- **Libraries belong to one engine build.** A library made for another build, other needs, other edits or passes is
  refused at `AddDirectory`, with the reason in `CKBR_LIBRARY`. Rebuild libraries when the engine is
  rebuilt from changed sources.
- **Scripts that only wait are not visited** (`include/reck2/own/sleepers.hpp`). CK's execution statistics count
  fewer executions. A raw pointer kept to a countdown parameter reads an old number while its script sleeps.
- **The object list.** A host that swaps elements of the behavior manager's object list in place (same buffer, same
  length) must call `CKBehaviorManager::SortObjects` so the engine notices.
- **Edits at run time are caught, not forbidden.** A script whose structure changes leaves compiled code and is looked
  up again; under `Ask` the host hears of it at the next tick boundary.
- **No threads.** The engine starts none. Many instances in one process are expected; state belongs to a context or a
  runner, not to the process (the one exception is the program's `new`/`delete`).
- **Several headless worlds.** One game directory. Register plugins before the first world runs. Worlds take turns
  on one thread or run on a host thread each. A world is on one thread at a time. Create and close them in any order,
  shut down after the last context. Drawing and sound devices are not covered. Each world that stitches takes 64 MB of
  addresses (16 MB on 32 bits) in the low 2 GB for its code. On Windows x64 27 fit; the scripts of the next one are
  interpreted, with the same results. Use `const auto turn = engine.enter();` around direct calls through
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
