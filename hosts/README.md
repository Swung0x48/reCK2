# Hosts

[Runtime selection and the CK-only host check](../docs/host-runtime.md)

[BallanceMMO](https://github.com/Swung0x48/BallanceMMO/tree/reck2) supplies the headless engine.
[BallanceTASStudio](https://github.com/Swung0x48/BallanceTASStudio/tree/reck2) supplies its recipe and player.
[The input table](../sdk/inputs.txt) pins one commit from each host's `reck2` branch.
All builds export the same engine and game edits. Studio applies its common patches
in filename order, then the selected flavor's patches, then BallanceMMO's session
and rollback patches from `cmake/headless`. The latter are also used by the standalone
simulation. IVP exposes the contact comparator query. physics_RT owns surface removal.

## Building

Use a separate output folder per build. Start with the following command and add
the options in the table. The [patch list](../sdk/patches/order.txt) identifies
which patches each build adds to the unmarked ones. Studio's switches are
patch 0006 of the pinned Studio commit.

```sh
python sdk/engine.py --studio STUDIO --bmmo MMO --out OUT
```

| Build | Options | Adapter | Additional patches |
|---|---|---|---|
| Batch player with reCK2 scripts | `--target BallanceMMOSimTool` | On | `own` |
| SDK comparison with CK2 scripts | `--reference --target ck_load` | Off | None |
| CK2 reference player | `--reference --target BallanceMMOSimTool` | Off | `reference` |
| CK2 behavior counts | `--census` | Off | `reference` and `census` |

The player and AOT printer share BallanceMMO's game recipe in `sim/ck_script_adapter.cpp`.
It selects graphics, sound, camera and random draws and applies the game's edits.
The CK2 players use `reference_needs/` for substitutes and `states/` to write their states.
They keep the redirected explosion links in CK2's original order for object dumps.
The counter records every entry to `CKBehavior::Execute`, including menu calls and nested graphs.
They take no snapshots. `--export-states MS DIR` writes the world at the first frame of the level and
then once every MS of game time, for `state_diff.py`. No engine reads these files.

TT Simple Shadow and TT Extra convert old pointer locals to buffers on attach and load.
All builds use the same blocks. Script snapshots include the two buffers. Studio separately
recreates missing shadow materials by ID. TT Extra's compiled site binds the local buffer
and has a new script key. Strict playback needs rebuilt libraries for scripts with that site.
For a missing script, use `--interpret-only` to interpret it or `--interpret` to allow stitching.

For the Studio presenter, build the x64 player with `--render`. The
OpenGL driver requires a working graphics session even for a hidden
window. The ordinary headless player uses the NULL driver.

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
| `--modules DIR` | a folder of script libraries for the effective set |
| `--view-update on\|off` | override the end-of-step view policy |
| `--interpret`, `--interpret-only` | what scripts without a library run by |

More: [`skills/reck2-tools`](../skills/reck2-tools/SKILL.md). How to do the same in another program: [`skills/reck2-host-integration`](../skills/reck2-host-integration/SKILL.md).

## Updating the view between steps

Choose once at the end of each successful game step, before publishing
a frame or taking a snapshot. A presenter calls `Render()` on a drawn
frame. On an undrawn frame the shared BallanceMMO host calls
`UpdateViewWithoutDrawing(context, mode)` from `sim/update_view.cpp`.
An installed presenter makes that same choice on behalf of the host.
Never do both. A normal caller of `headless_engine::tick` needs no extra
call. The implementation uses the public CK2 headers and VxMath.

The batch player updates the view by default for picture, camera or
sound. Pure replay and simulation skip it by default. Both overrides
are available. Studio has its own per-record accuracy switch, on by default.

With the update off, small balls can be a few hundredths of a unit away
from where they are in the drawn game and, in an extreme case, a ball can
be collected one frame earlier or later.

| Batch request | Default | Library folder |
|---|---|---|
| client, or no `--needs` | on | `picture+sound+camera+random` |
| timeline | on | `camera+random` |
| replay, simulation, nothing | off | `nothing` |
| random alone | off | `random` |

Enabling the update adds camera follow and the random sequence that
places particles. Use `camera+random` for an explicitly enabled replay.
Disabling it leaves independently requested needs in place.
The AOT printer takes the sets it is given. Counting uses the corresponding
`-counted` folders.

The headless engine starts with `view_update::off`.
Choose `score_positions` for the stock game when only the camera and the
six orbiting score sprites' relative positions are observed. Child emitters
keep motion and lifetime to supply the hierarchy bounds used for culling.
A trace-only client batch also uses this path. Use `full` for presentation,
custom maps or reusable picture snapshots. The shared host owns the update.
Studio selects the policy for its records.

## Checking several worlds

Use one game directory. The host starts the engine and registers the plugins before creating the first context.
Worlds may take turns on one thread, or each runs on a host thread of its own. Either way one world is on one
thread at a time, and worlds are created, loaded and closed in any order, also while others run. Only the last
release shuts down CK. This holds for a headless host on the stock levels without drawing or sound devices.
Register and swap plugins and script libraries' directories only before the first world and after the last.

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

Add `--at-once ROUNDS`, and `--with LEVEL RAW` for each further recording, to play every recording on a thread of its
own, ROUNDS times, each time in a new world. The worlds of an even round start together. In an odd round each starts
as soon as its last one has closed. The later rounds are compared with the first inside the program, and the first with
a run alone, made last. Any difference is a failure. Whole trace records and the run counts of the scripts are
compared only with `--trace` and `--script-profile runs`. The run alone of recording N writes OUT/N: compare its trace.bin,
events.bin, level.bin and runs.tsv with those of another process (`--trace --script-profile runs`). With
`--snapshots MS --ss-gate SEED` every world also saves and restores its own snapshots meanwhile. A world also says how
many scripts its first round interpreted: with `--interpret` it is 0.

## The reference player's needs

It takes three sets and no other. Its view update follows the table above. With `--export-states` it always updates
the whole view, so that states can be compared with those of a full run.

| Set | Promise |
|---|---|
| `client`, or no `--needs` | everything, byte for byte |
| `timeline` | picture, sound, two scripts and the mouse lookup left out; outputs byte for byte |
| `replay` | the result of the run only |

Only `replay` disables loading bitmap and sound data through CKContext in the reference player.
Use [replay_diff.py](tools/replay_diff.py) for it. It allows differences in camera position
and direction and still compares camera yaw, inputs, forces, events and the end result.

Rules of the comparison: [`docs/impl/own-player-gate.md`](../docs/impl/own-player-gate.md).
