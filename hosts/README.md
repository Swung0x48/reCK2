# Hosts

[Runtime selection and the CK-only host check](../docs/host-runtime.md)

[BallanceMMO](https://github.com/Swung0x48/BallanceMMO/tree/reck2) supplies the headless engine.
[BallanceTASStudio](https://github.com/Swung0x48/BallanceTASStudio/tree/reck2) supplies its recipe and player.
Fetch both `reck2` branches with their history. [The input table](../sdk/inputs.txt) pins a pair of commits for each build.

| Build | Host pins | Library patches |
|---|---|---|
| Batch player with reCK2 scripts | BallanceTASStudio and BallanceMMO | [order.txt](../sdk/patches/order.txt) |
| SDK comparison with CK2 scripts | SDKStudio and SDKMMO | Same list without rows marked `own` |
| Frozen reference player | ReferenceStudio and ReferenceMMO | All of `hosts/ck2` |
| Reference behavior counts | CensusStudio and CensusMMO | Frozen set plus `own/census/engine.diff` |

Studio applies common patches in filename order, then the patches for the selected build.
The library patches in `ck2/` numbered 0006 and 0009 replace Studio's copies.
The player and AOT printer share BallanceMMO's game recipe in `sim/ck_script_adapter.cpp`.
It selects graphics, sound, camera and random draws and applies the game's edits.
The reference uses `unwatched/` for substitutes and `image/` for snapshots.
Both reference builds run CK2's own behavior classes and interpreter. The counter
records every entry to `CKBehavior::Execute`, including menu calls and nested graphs.
The [Studio](../sdk/reference/studio.diff) and [MMO](../sdk/reference/mmo.diff) changes
apply to exported sources only. They remove the old executor and kernel dependencies
from both host pairs. The script image uses the local snapshot sources.

## Building

Use a new output folder when changing pins, patches or players.

```
python sdk/engine.py --studio STUDIO --bmmo MMO --out OUT --target BallanceMMOSimTool
```

Use `--reference` with `ck_load` for the SDK comparison.
For the frozen player, stage Studio's recipe and sources with the command below.
Add `--census` for behavior counts and object dumps. Run the exported `engine/build/build_engine.py`
with its dependencies in the export's `third_party` folder.

```
python sdk/inputs.py --studio STUDIO --out EXPORT
```

## Player support in `own/`

| Files | Purpose |
|---|---|
| `host_needs.*` | Translate AOT edit names to game options |
| `kept_stores.*`, `kept_pack.*` | Reuse unpacked files and collision hulls |
| `allocator.*` | Supply the player's allocator |
| `runs_diff.py` | Compare behavior counts |

## Comparison tools

| Script | Question it answers |
|---|---|
| `replay_diff.py` | do two runs of a record have the same result? |
| `state_diff.py` | are two runs' engine states the same, apart from a written list? |
| `activity_diff.py` | do two runs execute the same scripts in the same order, tick by tick? |
| `script_times.py` | how long is the script phase, in total and per script? |
| `compare_scripts.py` | the same against ballance-tas |
| `script_groups.py` | which root scripts do the same work in both? |
| `menu_input.py` | makes an input that restarts, quits, falls or pauses |
| `reference-set.txt` | which set of reference outputs this tree is compared with |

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

Only `none` disables loading bitmap and sound data through CKContext in the reference player.
Use [replay_diff.py](tools/replay_diff.py) for this tier. It allows differences in camera position
and direction and still compares camera yaw, inputs, forces, events and the end result.

Rules of the comparison: [`docs/impl/own-player-gate.md`](../docs/impl/own-player-gate.md).
