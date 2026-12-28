# Hosts

What it takes to put reCK2 into an engine and a program that uses it. Patches and small sources only: the engine's sources, game files and recordings are not in the repository.

## Two programs are built from here

| Program | Script classes | Built by | Role |
|---|---|---|---|
| **The player** | reCK2's own | [`sdk/engine.py`](../sdk/engine.py) | the host that is developed and measured |
| **The reference player** | CK2's own | the same recipe with every patch of `ck2/` and `tas-studio/` | frozen; its outputs are what the player is compared with |

Both are BallanceTASStudio's headless player at the commit in [`sdk/inputs.txt`](../sdk/inputs.txt).

## Which patches each one uses

The player's list, in order, is [`sdk/patches/order.txt`](../sdk/patches/order.txt).

| Patches | The player | The reference player |
|---|---|---|
| `sdk/patches/*` (34) | all | none |
| `hosts/own/*.diff` (7) | all | none |
| `hosts/ck2/` 0006, 0009, 0097, 0098, 0099, 0100, 0102, 0103, 0104, 0106, 0107, 0109, 0116, 0120 | yes | yes |
| `hosts/ck2/` 0101, 0105, 0108, 0110, 0111, 0112, 0113, 0114, 0115, 0118 | no | yes |
| `hosts/tas-studio/*` (14) | no | all |

Why half of `ck2/` is not in the player: those patches change CK2's script classes, and the player has reCK2's classes instead. What they did for the rest of the engine lives on in `sdk/patches` under the same number.

## Folders

| Folder | Holds | Used by |
|---|---|---|
| `own/` | the player's patches and sources | the player |
| `ck2/` | patches to CK2 and a few building blocks | both, see above |
| `tas-studio/` | patches to the headless player | the reference player |
| `unwatched/` | do-nothing blocks for picture and sound, and the lists of state they may change | both |
| `lean/` | lean code on CK objects: reads live graphs | the reference player, `ck_graphs` |
| `image/` | the script state as one block of bytes, the half that knows CK | the reference player |
| `tools/` | scripts that read and compare the players' outputs | checks and measurements |

### `own/`

| File | What it is |
|---|---|
| `0001-player.diff` | the batch player: options, load order, libraries, outputs |
| `0002-snapshots.diff` | snapshots inside a run, on reCK2's own script state |
| `0005-worlds-in-turn.diff` | two batch worlds on one thread, including a failed start |
| `0006-movement-clock.diff` | reset the movement check seed on its environment and verify it after restore |
| `0007-world-turn.diff` | bind the game random stream and arithmetic mode for a host turn |
| `host_needs.*` | the four needs (picture, sound, camera, random) and the table of what each keeps |
| `script_edits.*` | the host's edits to scripts, as rows of the table of changes |
| `kept_stores.*`, `kept_pack.*` | the stores a host may keep between runs: unpacked game files, collision hulls |
| `allocator.*` | the program's `new` and `delete` |
| `runs_diff.py` | did every behavior run as often in two runs? |
| `census/` | patches that make the reference player count runs and dump objects, for comparison |

### `tools/`

| Script | Question it answers |
|---|---|
| `replay_diff.py` | do two runs of a record have the same result? |
| `state_diff.py` | are two runs' engine states the same, apart from a written list? |
| `activity_diff.py` | do two runs execute the same scripts in the same order, tick by tick? |
| `script_times.py` | how long is the script phase, in total and per script? |
| `compare_scripts.py` | the same against ballance-tas |
| `script_groups.py` | which root scripts do the same work in both? |
| `notify_census.py` | who told each root script what? |
| `menu_input.py` | makes an input that restarts, quits, falls or pauses |
| `reference-set.txt` | which set of reference outputs this tree is compared with |

## Building

```
python sdk/engine.py --studio <checkout of BallanceTASStudio> --out <folder> --target BallanceMMOSimTool
```

- A patch that changed needs a new output folder.
- `--reference` builds the same world with CK2's own script classes; `ck_load` only.
- Each patch says at its top what it is for and what it depends on.

## What a host tells the player

| Option | Meaning |
|---|---|
| `--needs SET` | `picture`, `sound`, `camera`, `random` joined by `+`; `nothing`; or `client`, `timeline`, `simulation`, `replay` |
| `--modules DIR` | a folder of script libraries for that set |
| `--interpret`, `--interpret-only` | what scripts without a library run by |

More: [`skills/reck2-tools`](../skills/reck2-tools/SKILL.md). How to do the same in another program: [`skills/reck2-host-integration`](../skills/reck2-host-integration/SKILL.md).

## Checking two worlds

Use one game directory. The host starts the engine and registers the plugins before creating the first context.
Create, load and close worlds only between turns, with every other world idle. Close in either order. Only the
last release shuts down CK. Run one world at a time on one host thread. There is no support for concurrent execution.

A headless engine starts with the game at 24-bit precision. Its first hull, even one from the store, selects
64 bits. Use `const auto turn = engine.enter();` around a batch of direct CK or physics calls, including
snapshots. A turn puts back the caller's selection on any exit. End the turn before handing a paused world to
another host thread or closing it. The batch host also binds its own redirected random stream for the turn.
The CK effects stream, the physics manager's ball pieces and the IVP movement checks have independent state.

Add `--pair LEVEL RAW` to a source-physics batch run to alternate inputs with a second recording. Both inputs
use the same needs and compilation options. Each world closes as soon as it finishes. The first writes the
ordinary binary results and done.json in OUT, the second in OUT/pair. Compare trace.bin, events.bin, level.bin
and the end and game clocks in done.json to separate solo runs with `--trace`. Wall times have no meaning here.
With `--pair-menu`, a second context fails to load a composition and is closed, then a fresh neighbor stays in
the menu. Only the first world has outputs. These checks do not use snapshots, custom maps or the 2002 DLL.

## The reference player's tiers

The reference player has an older option, `--unwatched`, with tiers of its own. The player does not take it.

| Tier | Equals | Promise |
|---|---|---|
| off | `--needs client` | everything, byte for byte |
| `age` | | picture and sound left out; outputs byte for byte |
| `draws` | | `age` without the particles themselves |
| `skip` | `--needs timeline` | `age` without two scripts and the mouse lookup |
| `none` | `--needs replay` | the result of the run only |

Rules of the comparison: [`docs/impl/own-player-gate.md`](../docs/impl/own-player-gate.md).
