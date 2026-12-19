# Inventory: hand-written Virtools script-graph walks, host writes and script-state caches

Input for the "script compiler" design (an IR of every script graph read at the session anchor).
Read-only survey of `D:/repos/BallanceMMO`, branch `collision-overhaul`, HEAD `617afd17`.
The tree has uncommitted edits by others (`core_host.cpp`, `physics_world.cpp`, `session_client.cpp`,
`trafo_catchup.hpp`, `client_platform.hpp`, ...). All line numbers refer to the working tree as read on
2026-12-17. Paths below are relative to `D:/repos/BallanceMMO/` and use these short forms:

- `G/` = `BallanceMMOCommon/include/game/`
- `S/` = `BallanceMMOCommon/include/session/`
- `PS` = `BallanceMMOCommon/src/physics/physics_state.cpp`
- `PW` = `BallanceMMOServer/sim/physics_world.cpp` (the server's world)
- `SC` = `BallanceMMOServer/sim/session_client.cpp` (the headless client)
- `CH` = `BallanceMMOClient/session/core_host.cpp` (the retail mod's core host)

"Not determined" means the code I read does not say.

## Classes (coordinator's scheme)

- **CACHE**: a runtime cache of script state. A struct-copy snapshot would make it unnecessary.
- **QUERY**: a read-only graph walk. An IR query could answer it.
- **TRANSFORM**: a graph or CK-state rewrite that changes behaviour for multiplayer. It must survive as
  a host-declared transform.
- **HOST-WRITE / INIT**: a host write into scripts, or an initial-state fix. It becomes a declared
  external input.

Hosts: **R** = the retail client (mod, `CH`), **H** = the headless client (`SC`), **S** = the server's
world (`PW`). SimTool runs the same code as H and S; it is not listed separately.

## Summary table

| # | Item | Class(es) | Hosts | What replaces it |
|---|---|---|---|---|
| A1 | `array_reads.hpp` census + `written_cells` | QUERY | R H S (census log); R H (written_cells in the rollback binding) | IR query: blocks whose target or input resolves to array X, by prototype access class and constant row and column pins; writers of a column, by root. |
| A2 | `script_feeds.hpp` | QUERY | R H S (inside `select`) | IR edge query: parameter-out to destination across roots, plus operation outputs. Its only consumer is cache gating, so it is moot once caches go. |
| A3 | `proximity_union.hpp` (rewire, identity copies, unit copies, place) | TRANSFORM (anchor) + HOST-WRITE (per tick) | R H S | Declared transforms: rebind the ObjectA source of TT Scaleable Proximity; give an identity Get Cell a private array; duplicate a "unit" sub-graph per slot. The per-tick frame, cell and latch placement becomes declared external inputs. |
| A4 | `force_block_alias.hpp` | QUERY | R H S | IR stable block path (owner, root, walk position). |
| A5 | `sector_deactivate_pin.hpp` (N2) | TRANSFORM | R H S | Declared transform: feed input 2 of Set Cell [0][2] in two named groups a constant 0. |
| A6 | `checkpoint_phase.hpp` (N4) | TRANSFORM | R H S | Declared transform: retarget the CurrentLevel[0][4] Set Cells and Get Cells of the checkpoint chain to a private array. |
| A7 | `depth_test.hpp` | TRANSFORM + HOST-WRITE (per-tick rule) | R H S | Declared transform: pin the Test threshold. The host rule becomes a native "system" or a declared input. |
| A8 | `sector_cell_split.hpp` (B2SX) | TRANSFORM | R H S | Declared transform: retarget the [0][1] Set Cell of activate Sektor to a private array. |
| A9 | `tutorial_exit.hpp` (exit + factor hold) | HOST-WRITE (exit IO at frame 16) + TRANSFORM (factor hold) | R H S | Exit: declared external input (activate IO X at frame N). Hold: declared constant-feed transform. |
| A10 | `trafo_sets.hpp` (变球集合) | TRANSFORM (per-player copies of 8 scripts) + INIT (level reference, ICs) + HOST-WRITE (run_trafo, quiesce, hold cancels) | R H S | Declared "instantiate script set per player" transform with a declared initial-state source. Explosion and reset become declared inputs. |
| A11 | `trafo_catchup.hpp` | HOST-WRITE (per live frame) | R H | Declared external input (an injected poll result) or a host-side predicate. |
| A12 | `mirror_clones.hpp` | none (no script walk; copies an entity without scripts) | S H (`mirror_clones`); R (`mirror_entity_contract`) | Not in scope for the IR. |
| A13 | `sector_activation.hpp` (hold + `run_sector_pass`) | TRANSFORM (Execute Script hold) + HOST-WRITE (pass, re-issued activations) | R H S | Declared transform: null the Script input. The pass becomes a declared external input (cells + activate root). |
| A14 | `sector_placement.hpp` (script parts) | QUERY (builder block, hot check) + TRANSFORM (copies scripts with modules, stops them) | R H S | Declared "instantiate module hierarchy" transform. The IR must take in the copied roots. |
| A15 | `unique_part_names.hpp` | QUERY (+ entity rename, not a graph edit) | R H S | IR query: objects referenced by any parameter. |
| A16 | `level_intents.hpp` | QUERY (last-frame messages, active flag) + HOST-WRITE (send message) | R H (watch); H (send; R: not determined) | IR/runtime query of root activity; the message send is a declared input. |
| A17 | `written_cells_memo.hpp` | CACHE (of the A1 query) | R H | Gone with an IR: the query result is fixed at the anchor unless a declared transform changes it. |
| A18 | `material_initial_state.hpp` | INIT | R H S (through A10) | Not a script item; part of the declared initial state of copied materials. |
| A19 | Random block replacement (随机块替换) | TRANSFORM (function swap) + HOST-WRITE (seed) | R (open physics_RT only) H S | Declared block override: "Random" means deterministic PRNG with host-seeded state. |
| C1 | `BMMO_SCRIPT_REUSE` quiet reuse (OPC/OPC2) | CACHE | R H | Struct-copy snapshot |
| C2 | Kept source `BMMO_REUSE_KEPT` | CACHE | R H | Struct-copy snapshot |
| C3 | Copy plan `BMMO_COPY_PLAN` (`script_slots::plan`, `emit_plan`) | CACHE | R H | Struct-copy snapshot |
| C4 | Slot images and slot memo `BMMO_SLOT_MEMO` (副本缓存) | CACHE (the base/delta images are a record format) | R H | Struct-copy snapshot of the copies |
| C5 | Restore skip `BMMO_RESTORE_SKIP` | CACHE | R H | Struct-copy restore (memcpy) |
| C6 | Restore plan `BMMO_RESTORE_PLAN` | CACHE | R H | Struct-copy restore |
| C7 | Trafo held / RC4 dormant ledger `BMMO_TRAFO_HELD` (变球保持) | CACHE | R H | Struct-copy snapshot |
| C8 | Slot cells skip `BMMO_SLOT_CELLS` (in `place`) | CACHE (write-skip) | R H S | Unneeded if A3's placement becomes a declared input |
| B* | `note_script_write` sites | HOST-WRITE (generation bump) | see Part B | Every site becomes a declared external input. The generation goes away with the caches. |

Server and caches: the server's world records no rollback history. It captures only the portable record
for a resync state (`script_replay::capture_portable`, called from `PW`). The `reuse_request` / memo path
belongs to `script_replay::capture` (`G/script_replay.hpp:1416`), and its callers are the client binding
(`S/rollback_binding_scripts.hpp`), `CH` and SimTool. Whether the server's portable capture touches any
memo is not determined in detail. Its slot map is hooked (`PW`: `script_hooks_.slots`), but the slot memo
only serves an "observing" capture, which only the reuse path sets.

---

## Part A: walks and transforms

### Shared pieces the walks rely on

- **Selection** (`G/script_replay.hpp:1204` `select`; `G/session_host_support.hpp:555`
  `session_script_selection`). A root is selected when:
  - its owner name starts with `P_` but not `P_Extra`, or with `PE_` (`is_mechanism_script`, :1164); or
  - it is named `Gameplay_SectorManager`; or
  - it is a trafo script by name (`is_trafo_script`, :1183 → `S/resync_rules.hpp:39`), and only without
    trafo inputs.

  Roots are ordered by owner priority, then by id. `selection::fed` comes from A2.
  `keep_local_script` (`S/resync_rules.hpp:47`) is another name rule: `PE_Balloon*` owners and trafo names.
  **Name-based throughout.**
- **Block kinds by GUID**: force block = SetPhysicsForce GUID (`is_force_block`, :507); joint blocks are
  four GUIDs (`is_joint_block`, :517); the listener is PhysicsCollDetection (:362).
- **Recorded cells**: CurrentLevel[0][4], IngameParameter[0][1] and IngameParameter[0][2]
  (`cell_of`, :2001).
- **Lookups**: `find_root_script` / `find_sub_behavior` (`G/menu_driver.hpp:31`, :49) look up by name.
- **Existing CK-free graph IR**: `session::units::graph_model` (`S/mechanism_units.hpp:103`), filled by
  `proximity_union::extract_model` (`G/proximity_union.hpp:1625`). It holds blocks (prototype, parent,
  children, inputs with real source, outputs with destinations, locals, target, walk position), links
  with initial delay, and operations. `find_unit` (`S/mechanism_units.hpp:179`) runs on it.
  `trafo_reference` (`G/trafo_sets.hpp:182`) and `script_slots::plan` are two more partial IRs.

### A1. `array_reads.hpp`: array-read census and the record's written-cell columns. Class QUERY.

- **Files and functions** (`G/array_reads.hpp`):
  - `array_reads::run` :212, `collect` :408, `arrays_of` (~:597), `pin_named` :609, `constant_int` :630,
    `access_of` :666, `load_time_script` :682, `array_writers` :710, `row_source_of` :744,
    `classify` :809, `sound_flow` :937, `anchor_log` :370;
  - `written_cells` (two overloads, ~:153 and ~:190), `watch_of` :456, `cells_key` :511, `table_of` :552.
- **Purpose.** For every block of every selected, non-keep-local script, it lists each data array the
  block works on. Each entry is classified as recorded, private, load-time, unwritten, sound, collectible
  or unrecorded. `written_cells` decides which (array, column) pairs the record's written-cell section
  carries (record v6 `kSectionCells`).
- **Pattern matched:**
  - an array = the block's target, or any input whose `GetRealSource()` is object-typed and resolves
    (`GetValueObject(FALSE)`) to a CKDataArray;
  - the prototype name maps to read / write / both through hard-coded sets (:666);
  - the row pin is named "Row Index"; the column pin is "Column Index", "Column" or "Sorting Column";
  - a pin is a constant when its source is an int local of the same root that no CKParameterOut of that
    root writes (`constant_int` / `written`);
  - column-confined writers: Set Cell, Column Transform, Column Operation;
  - load-time roots: `Levelinit*` or a name containing `_Init`;
  - private arrays: names containing `BMMO_` or `#BMMOId_`;
  - collectible rule (`S/collectible_rules.hpp`): Set Cell rows from Iterator / Iterator If with constant
    pins;
  - sound flow: link and parameter reachability until sound / flow / same-array blocks.
- **When.** At the anchor, in all three worlds (`PW:447`, `SC:3141`, `CH:4079`), log only.
  `written_cells` runs on every rollback binding (`S/rollback_binding_scripts.hpp:227`), memoised by A17.
- **Modifies?** No. Reads with `update = FALSE`, so no operation runs.
- **Pattern not found.** Nothing is refused. Any map is classified; unknown prototypes on an array count
  as "both". Name rules such as `_Init` and `BMMO_` can misclassify custom maps (not determined whether
  this has happened).
- **As an IR query:**
  - "every block whose target or input resolves to array A; its access class; its constant row and
    column";
  - "every writer of A[*][c], grouped by root";
  - "is pin p's source a local that no output of its root writes";
  - "transitive consumers of block b's links and outputs, confined to graph g".

### A2. `script_feeds.hpp`: parameter links that cross roots. Class QUERY.

- **Functions:** `script_of_parameter` `G/script_feeds.hpp:31`, `script_feeds` :51. Called from
  `select` (`G/script_replay.hpp:1204`) to fill `selection::fed`.
- **Purpose.** It finds roots whose bytes can change without the root running. Such a root is "fed": a
  CKParameterOut of a block in another root has a destination in it, or a parameter operation's output
  (any root) has a destination in it. Fed roots are excluded from every reuse cache.
- **Pattern:** every CKParameterOut with destinations; the owner chain (block or operation) up to the
  root. No names.
- **When.** At every `select`: the anchor, and re-selection.
- **Modifies?** No.
- **Not found.** Returns an empty list. Generic.
- **As an IR query:** "edges out→destination where root(out) ≠ root(dest), or out is an operation's
  output". With struct-copy snapshots the consumer (cache gating) disappears.

### A3. `proximity_union.hpp`: the proximity union ("rewire"), identity copies and per-slot unit copies. Class TRANSFORM + per-tick HOST-WRITE.

- **Functions** (`G/proximity_union.hpp`):
  - anchor side: `rewire` :182, `copy_units` :1864, `rewire_probes` :1218, `rewire_identities` :1298,
    `make_no_ball` (~:1437), `classify` :245;
  - per tick: `place` :304, `place_slot_identity` :1577;
  - teardown: `release` :887;
  - helpers: `extract_model` :1625, `structure_of` :1713, `set_children` :1802;
  - also `proximity_operation_on` (~:80), `level_options` (~:131), `signature` (~:822),
    `capture` / `restore` of the hold section (~:562, ~:725).
  - Host wrappers: `PW:323` (class `all`, before the selection; `classify` at `PW:337`), `SC`
    `rewire_proximity`, `CH:4055`.
- **Purpose.** Every world must run each mechanism's ball sensors against the same ball choice, and
  under WORLD_PLAYER_MECHANISMS one copy per player slot.
- **Pattern matched:**
  - **Probes:** every behaviour with prototype `TT Scaleable Proximity` whose input 1 (ObjectA) real
    source holds the entity `Ball_Pos_Frame`. It reads `GetValueObject` with the default update, as the
    server always did. It also reads input 0 Distance, input 3 Barycenter, inputs 4/5 exactness, local 2
    Use Outputs and local 3 axes. Barycenter == 1 refuses the whole rewire. The mechanism class requires
    a selected, non-keep-local root.
  - **Identity reads:** every `Get Cell` whose target resolves to `CurrentLevel` and whose input 1
    (column) equals the index of the column named `ActiveBall`. The read must sit in a root with a
    rewired probe, and exactly one rewired probe must have a behaviour link from one of its outputs to
    one of the Get Cell's inputs in the same graph (the "gating probe").
    - "by-name" kind: a parameter operation reads output 0. It is found by scanning every
      CKParameterOperation for an input whose direct source is that output.
    - "body" kind: anything else.
  - **Units** (`copy_units`, Q7): built from `extract_model` and `find_unit`:
    - the consumers of the identity output;
    - the link path from the probe;
    - the locals written and read;
    - shape `graph` (a whole sub-graph, e.g. the fan's Physics Force) or `blocks` (probe + Get Cell +
      Test with the Get Name operation);
    - refusals: an overlap, a third shape, a "hot" source (a non-zero POINTER parameter, i.e. a live
      controller or joint).
  - Names: frames `BMMO_Prox_<owner>_<walk>[_S<k>]`; copies `CurrentLevel#BMMOId_<owner>_<walk>[_S<k>]`.
    `walk` is the pre-order position in the root.
- **When.**
  - The rewire runs once at the anchor (and again on a re-anchor: `release` first).
  - `place` runs before the behaviour pass of every live and every replayed tick.
  - `release` runs at session end and on a re-anchor.
- **Modifies:**
  - (a) Creates a 3D entity per probe and a CKParameterLocal naming it, then `SetDirectSource` on input 1
    (`rewire_probes`).
  - (b) `CopyObject(CurrentLevel)` per identity read (data copied), a local naming it, and
    `SetDirectSource` on the Get Cell's target.
  - (c) Creates `BMMO_NoBall`.
  - (d) Units: `CopyObjects` of the unit blocks, links and operations. It adds them to the parent graph
    and re-orders the graph's `m_SubBehaviors` through a protected-member pointer (`set_children`), so
    the copies run after the originals. It adds fan-out and fan-in links with the original's initial
    delay, and registers slot base images in `script_slots` (:2031, :2161).
  - (e) Per tick: `SetPosition` on frames; `SetElementObject` on the copies' ActiveBall cell; on a stale
    latch, `SetOutputParameterObject(0, …)` on the Get Cell (which propagates to destinations). The latter
    calls `note_script_write`, or `script_slots::mark` for slot reads (Part B).
  - (f) `release` puts the original sources back (direct or shared) and destroys everything in one batch.
- **Not found.**
  - No `Ball_Pos_Frame`, no CurrentLevel, or no ActiveBall column: the rewire refuses with a reason
    (:1224, :1302, :1310).
  - A read with ≠ 1 gating probe, Barycenter 1, or a unit refusal: everything is released and the reason
    is returned.
  - The hosts end the session on a refusal (`PW` returns false at the anchor; `SC`/`CH` "a refused rewire
    ends the session").
  - A map with no matching probes rewires 0 blocks and succeeds.
- **As an IR query:**
  - "blocks of prototype P whose input i resolves to object O";
  - "Get Cell blocks on array A whose constant column = index_of(A, 'ActiveBall')";
  - "for block b, the IR blocks with a link out→in into b in the same graph";
  - "readers (operations or blocks) of output o";
  - the unit: consumers closure + link path + written-and-read locals (`find_unit` already runs on an
    abstract model).
  - The rewrites become declared transforms on the IR: "rebind input", "give read a private array",
    "clone sub-graph k times with fan links".

### A4. `force_block_alias.hpp`: force-block census for world-independent controller names. Class QUERY.

- **Functions:** `force_block_census` `G/force_block_alias.hpp:46`, `build_force_alias_table` :85.
  `outside_force_blocks` is at `G/navigation_graph.hpp:172`.
- **Purpose.** It names every SetPhysicsForce block (by root owner name and pre-order walk position) so
  savestates can name the IVP controllers the same way in every world. Blocks under Gameplay_Ingame are
  marked "outside".
- **Pattern:**
  - every root (`GetParent()==nullptr`) sorted by id, walked pre-order, skipping the union's slot copies;
  - force block = GUID (`is_force_block`);
  - "outside" = any SetPhysicsForce prototype-name match under `Gameplay_Ingame`.
- **When.** At the anchor, after the placement and the union's copy step: `PW:359`, `SC:3135`, `CH:4068`.
- **Modifies?** No. It is a read-only census. It installs a name table in the bridge (not a graph edit).
- **Not found.** An empty table. Generic.
- **As an IR query:** "all blocks with prototype GUID g, with (root owner, pre-order index)". With an IR
  each block has a stable path anyway.

### A5. `sector_deactivate_pin.hpp`: N2, the checkpoint deactivation pin. Class TRANSFORM.

- **Functions:** `pin_deactivate_cell` `G/sector_deactivate_pin.hpp:76`, `repin_deactivate_cell` :131,
  `unpin_deactivate_cell` (~:147), `deactivate_chains` :188, `pin_checkpoint_deactivation` :199,
  `repin_…`/`unpin_checkpoint_deactivation` (~:229/~:238).
- **Purpose.** Stop the level's own checkpoint and level-reset chains from deactivating a sector.
- **Pattern:**
  - the root `Gameplay_Events` with direct child group `activate Sektor`, and the root `Event_handler`
    with direct child `reset Level` (`find_direct_child`, deliberately not depth-first);
  - in each group's direct children, exactly one `Set Cell` with input 0 (row) = 0 and input 1
    (column) = 2, whose target is `IngameParameter` or unreadable;
  - its input 2 (Value) real source must be an int.
- **When.** At the anchor in all three worlds (`PW:390`; `SC` anchor; `CH:267`). Re-pinned by the
  clients' per-frame guards (`SC:2386`, `CH:5143`). Handed back at the next session (H) or the session
  end (R). The server never hands back.
- **Modifies:** creates the int local `BMMO_SectorKeep`=0, then `SetDirectSource(zero)` on input 2. It
  records the direct source, the shared source and the real source for the hand-back.
- **Not found.** The group or block is missing or doubled, or Value is not an int: "NOT pinned (reason)".
  It is logged per chain and nothing changes. The session continues.
- **As an IR query plus transform:** "in graph `<root>/<group>`, Set Cell blocks whose constant
  (row, col) = (0, 2)" → declared transform "feed input Value a constant 0".

### A6. `checkpoint_phase.hpp`: N4, the checkpoint chain's private phase cell. Class TRANSFORM.

- **Functions:** `checkpoint_phase_split::apply` `G/checkpoint_phase.hpp:112`, `keep` :236,
  `restore` (~:254), `is_phase_cell` :358, `collect`, `find_in_tree`, `find_all_in_tree`, `row_objects`,
  `other_writers`.
- **Purpose.** CurrentLevel[0][4] has two writers that run out of sync in a session (the sector manager
  and the checkpoint chain). The chain's writers and the checkpoints' readers get a private copy.
- **Pattern:**
  - `Gameplay_Events` → depth-first `activate next Checkpoint`;
  - exactly 2 `Set Cell` blocks (prototype) with target CurrentLevel and constant row 0, col 4 (pins 0
    and 1, read with update FALSE);
  - optional: `Event_handler` → every `deact. Checkpoints` group → Set Cells of the same cell;
  - readers: the `Get Row` blocks of the chain and of `set first Checkpoint` → their target arrays
    (≠ CurrentLevel) → every object in OBJECT or object-parameter columns → those entities' scripts →
    every `Get Cell` of CurrentLevel[0][4];
  - a reader in a mechanism script refuses the whole split.
- **When.** At the anchor in all three worlds (`PW` ~:419, `SC` anchor, `CH:3842`). `keep` runs per frame
  on clients (`SC:2383`, `CH:5150`). `restore` runs at session end (R) or the next anchor (H).
- **Modifies:** `CopyObject(CurrentLevel)` named `_BMMO_CheckpointPhase`, with cell [0][4] set to 1 via
  `SetElementValue`. Creates a DATAARRAY local `BMMO_CheckpointPhase`. `SetDirectSource` on every found
  block's target. A partial failure is undone.
- **Not found.** Any mismatch returns a reason and changes nothing; the session continues with an error
  log.
- **As an IR query:** "Set Cell / Get Cell with target A and constant (0,4) in subtree X"; "entities in
  object columns of array B → their roots". The transform: "retarget these blocks' Target to a private
  copy of A initialised with cell=1".

### A7. `depth_test.hpp`: DepthTest replaced by a host rule. Class TRANSFORM + HOST-WRITE.

- **Functions:** `depth_test_rule::apply` `G/depth_test.hpp:83`, `keep` :214, `restore` (~:228),
  `step` :258.
- **Purpose.** The level's fall handler removes props at a per-world iterator phase. It is pinned off;
  every world runs the same predicate at one point of each tick.
- **Pattern:**
  - `Gameplay_Ingame` → exactly one direct child named `DepthTest`;
  - in it, exactly one each of the prototypes `Test`, `Physicalize` and `Group Iterator`;
  - a link from Test output 0 to Physicalize input 1 (Unphysicalize);
  - the graph's own input links to exactly one block (the threshold Op), whose output 0 is FLOAT;
  - Test reads that output on operand 1 or 2, directly or through one of the output's destinations;
  - the operator (input 0) must be "y below" (3/4 with operand B, 5/6 with operand A);
  - the group named `DepthTest`.
- **When.** `apply` at the anchor in all three worlds (`PW` ~:405, `SC` anchor, `CH:3903`). `keep` per
  frame on clients (`SC:2395`, `CH:5159`). `step` before the behaviour pass of every live and replayed
  tick (`PW:1112`; clients through the platform `depth_test`).
- **Modifies:**
  - creates the float local `BMMO_DepthTestOff` = −FLT_MAX and `SetDirectSource` on the threshold input;
  - per tick: reads the Op output, unphysicalizes bodies via the backend, `Show(CKHIDE)` and
    `SetPosition(0,0,0)` on the entity.
- **Not found.** It returns a reason and nothing is pinned. The level's block runs (clients' body guard
  refuses it). Logged.
- **As an IR query:** "child graph named N of root R; its blocks by prototype; link Test.out0 →
  Physicalize.in1; which operand reads Op.out0 or its destinations". The rule itself is a host "system"
  outside the script engine (a declared input).

### A8. `sector_cell_split.hpp`: B2SX, the chain's private [0][1] cell. Class TRANSFORM.

- **Functions:** `sector_cell_split::apply` `G/sector_cell_split.hpp:66`, `keep` :141,
  `restore` (~:154), `read` (~:177), `is_sector_cell` :215.
- **Purpose.** The own sector poll needs to read the chain's write, while the manager reads only the
  union's passes.
- **Pattern:** `Gameplay_Events` → direct child `activate Sektor` → exactly one `Set Cell` whose target
  resolves to `IngameParameter` with constant row 0, col 1.
- **When.** At the anchor, only when the activation hold (A13) is in force (`PW` ~:426, `SC` anchor,
  `CH:3856`). `keep` per frame on clients (`SC:2389`, `CH:5153`).
- **Modifies:** `CopyObject(IngameParameter)` named `_BMMO_SectorCell`; a DATAARRAY local
  `BMMO_SectorCell`; `SetDirectSource` on the Set Cell target.
- **Not found.** It returns a reason and nothing changes. Logged as an error; the session continues.
- **As an IR query:** same shape as A6, with one block.

### A9. `tutorial_exit.hpp`: the tutorial switched off (exit) and the frame-9 freeze held. Class HOST-WRITE (exit) + TRANSFORM (hold).

- **Functions:** `tutorial_exit::resolve` `G/tutorial_exit.hpp:69`, `activate` :108;
  `tutorial_factor_hold::apply` :272, `find_refresh_input` :347, `keep` :391, `restore` (~:403).
- **Purpose.**
  - Exit: Level 1's tutorial writes the physics time factor per world. Its exit path is triggered at
    frame 16 (`kTutorialExitFrame`) in every world.
  - Hold: the frame-9 write of 0 (and Gameplay_Refresh's freeze write) is fed the in-play factor.
- **Pattern:**
  - **Exit:** `Gameplay_Tutorial` / `Kapitel Aktion` / `Tut continue/exit` (direct children by name) →
    its `Set Physics Globals` → the block linked into its input 0 → that block's output 0 IO.
  - **Hold:** `Gameplay_Ingame` / `Init Ingame`'s only Set Physics Globals → input 1 float (in-play value,
    must be > 0); `Gameplay_Tutorial` / `Init`'s only Set Physics Globals with input 1 = 0.
  - **Refresh (DX2, optional):** Gameplay_Refresh's graph `Tutorial freeze/unfreeze` → Set Physics
    Globals whose input 1 reads a `Parameter Selector` output whose inputs are all 0 or in-play.
- **When.**
  - `resolve` and `apply` at the anchor in all three worlds (`PW:456/467`, `SC` anchor, `CH:3873/3884`).
  - `activate` right before frame 16: `PW:1120-1125`; clients through `session_client_core::pre_step` →
    platform `tutorial_exit` (`SC:2556`).
  - `keep` per frame on clients.
- **Modifies:**
  - exit: `CKBehaviorIO::Activate(TRUE)` on the output IO (live only, not replayed);
  - hold: creates a float local holding the in-play factor, `SetDirectSource` on input 1 of one or two
    Set Physics Globals. The original source is never written (propagation trap).
- **Not found.** It returns a reason. The exit or hold is skipped, logged "NOT found / NOT held". The
  Refresh part failing leaves the Init hold in place.
- **As an IR:** the exit becomes a declared external input "activate IO X of block Y at frame N"; the
  hold becomes a declared "feed input i of block B a constant".

### A10. `trafo_sets.hpp`: per-player trafo sets (变球集合). Class TRANSFORM + INIT + HOST-WRITE.

- **Functions** (`G/trafo_sets.hpp`):
  - level reference: `capture_trafo_reference` :611, `apply_trafo_reference` :643;
  - build and teardown: `quiesce_originals` :469, `build_trafo_set` :728, `run_trafo` :1320,
    `trafo_frame` :1360, `class trafo_hold` :1385 (`arm` :1389, `poll` :1439), `unmake_type_set` :1619,
    `remake_type_set` :1667, `ensure_trafo_set` :1874;
  - registry: `trafo_registry` :202 (`part` :234, `rebuild_part` :244);
  - helpers in `trafo_detail`: `original_script(s)`, `null_pointer_locals`, `copy_dependencies`.
- **Purpose.** Each player gets their own copy of the 3 piece frames, groups, materials and the 8
  Balls.nmo scripts. The explosion and reset become lockstep inputs.
- **Pattern:**
  - the 8 roots by name, owned by `All_Balls`: `Ball_Explosion_<T>`, `Ball_ResetPieces_<T>` for
    T ∈ Wood/Stone/Paper, `Ball_PaperWind`, `Ball_CollSound_Pieces` (in All_Balls' script order, with a
    by-name fallback);
  - entities `Ball_<T>Pieces_Frame`, groups `Ball_<T>_Pieces`, materials from the piece meshes;
  - inside the copies: blocks with the Activate Script prototype GUID (local 0 "Awake Object"); the
    explosion's local named `Referential`; force blocks; PhysicsCollDetection with a live pointer local;
    every POINTER local;
  - `trafo_hold`: Gameplay_Ingame / `Trafo Manager` → `Delayer` linked to `start Explosion`.
- **When.**
  - `capture_trafo_reference`: at level load, before any original explosion (`PW:151-165`,
    `SC:1868/3046`, `CH:2015/2252`).
  - `quiesce_originals` and builds: at the anchor and when a member needs a set (`PW:1432`, `SC:1899`,
    `CH:2030`).
  - `run_trafo`: when an input is applied.
  - `trafo_frame`: every tick, before the behaviour pass.
  - `trafo_hold::poll`: after every live frame.
- **Modifies (a lot):**
  - quiesce: unphysicalize originals, delete force controllers, `CallCallbackFunction(RESET)` on
    listeners, clear next-frame flags, `Activate(FALSE)`, `CKReadObjectState` on materials;
  - build: `CopyObjects` with custom dependencies, rename `<name>_Trafo<label>`, null every pointer local
    through `GetWriteDataPtr`, write the level reference into every copied block through
    `GetWriteDataPtr` plus `ActivateInput/Output` (the IO masks), create owner and ref entities,
    `AddScript`, `ModifyFlags`, `SetLocalParameterValue(0, FALSE)` on Activate Script, `SetValue` of
    `Referential`, register the set in the bridge (A19's function swaps), `SetObjectInitialValue`,
    capture built bytes (`capture_script_block`, :1153), invariants I0–I7;
  - `run_trafo`: `SetWorldMatrix` of the ref, seed, `ModifyFlags(ACTIVATENEXTFRAME|RESETNEXTFRAME)`,
    `registry.part().touch` (RC4 ledger, no generation bump);
  - `trafo_hold::poll`: clears the originals' activation flags.
- **Not found.** Fail closed with a named invariant: fewer than 8 scripts, a missing frame or group, no
  Referential local, bridge counts other than 5 Random / 3 Set Position. Everything made is destroyed.
  The host logs the failure; whether every host ends the session on it is not determined.
- **As an IR:**
  - QUERY: "roots of owner O named N"; "blocks by GUID / local name in root R".
  - TRANSFORM: "instantiate script set S per player with renamed refs" (CopyObjects remapping = IR clone
    with an object map).
  - INIT: the level reference is a declared initial state of the copies.
  - HOST-WRITE: explosion and reset activations, referential, seed.

### A11. `trafo_catchup.hpp`: the Trafo Manager's poll for re-stepped poses. Class HOST-WRITE.

Read from the working tree, which has uncommitted edits.

- **Functions:** `trafo_catchup::resolve` `G/trafo_catchup.hpp:74`, `sample` :131, `sample_place` :145,
  `arm` :167, `disarm` :200, `restore` (~:124).
- **Purpose.** Gameplay_Ingame is not replayed. When the own ball was inside a transformer's radius only
  during a re-step, the manager's poll is pointed at that transformer for one live frame.
- **Pattern:**
  - `Gameplay_Ingame` / exactly one `Trafo Manager` → exactly one `Get Nearest In Group`;
  - a link from its output 0 to a `Test` with operator 3 (<), input A = Get Nearest's output 1 (Distance),
    input B a positive float (radius);
  - Get Nearest input 1 (Position) source = vector (0,0,0); input 2 (Referential) present;
  - the attribute `TrafoType` on both the ball and the transformer.
- **When.**
  - `resolve` at the anchor on clients only (`SC` anchor, `CH:3914`).
  - `sample` before every replayed tick.
  - `arm` before a live frame's scripts (`CH:4512`).
  - `disarm` after it (`CH:4419`).
- **Modifies:**
  - `arm`: `SetDirectSource(nullptr)` on Referential, `SetValue` on the Position source parameter,
    `SetValue(FLT_MAX)` on output 1;
  - `disarm`: puts them back (Position = 0, the source re-shared or re-set).
  - No `note_script_write`; the root is not selected.
- **Not found.** "trafo catch-up: off (reason)". Nothing is sampled.
- **As an IR:** a declared external input that overrides a block's inputs for frame t, or better a
  host-side predicate.

### A12. `mirror_clones.hpp`. Not a script walk.

- **Functions:** `mirror_clones::get` `G/mirror_clones.hpp:80`, `release_player`, `mirror_entity_contract`
  :166.
- It copies a ball entity with CK_DEPENDENCIES_CUSTOM: object name and unique name only, so no scripts
  are copied. It walks no graph and writes no script.
- Hosts: S and H use `mirror_clones`; R uses `mirror_entity_contract` (a check only).
- Outside the script IR. Listed for completeness.

### A13. `sector_activation.hpp`: the checkpoint activation hold (N3) and `run_sector_pass`. Class TRANSFORM + HOST-WRITE.

- **Functions:** `run_sector_pass` `G/sector_activation.hpp:54`, `checkpoint_activation_block` :79,
  `feed_checkpoint_hold` (~:103), `hold_checkpoint_activation` :122, `checkpoint_activation_hold` :139
  (`apply` ~:145, `keep` :177, `restore` ~:206).
- **Purpose.** A crossed checkpoint's sector activation becomes a lockstep input. The chain's Execute
  Script no longer runs the manager; the host runs the manager at the stamped tick.
- **Pattern:** `Gameplay_Events` → depth-first `activate Sektor` → exactly one direct child with
  prototype `Execute Script` whose input 1 (Script) resolves to the root named `Gameplay_SectorManager`.
- **When.**
  - The hold: at the anchor (`PW:374` `hold_checkpoint_activation`; `SC` and `CH:3829` the class).
  - `keep` per frame on clients (`SC:2380`, `CH:5148`).
  - `run_sector_pass` at each union pass: `PW:924`, `SC:3404`, `CH:5186`.
- **Modifies:**
  - hold: a SCRIPT local `BMMO_SectorHold`=0, `SetDirectSource` on input 1;
  - pass: `IngameParameter[0][2]=0`, `[0][1]=sector`, `CKScene::Activate(manager, TRUE)`, then
    `note_script_write`.
- **Not found.** "NOT held/taken over (reason)", logged. The chain runs the manager itself, out of
  lockstep. A8 is then skipped.
- **As an IR:** a declared transform "null the Script input of Execute Script B" plus a declared input
  "sector pass (cells + activate root with reset)".

### A14. `sector_placement.hpp`: script-related parts only. Class QUERY + TRANSFORM.

- **Functions:**
  - `find_builder_copy_blocks` `G/sector_placement.hpp:152` (with `placement_detail::collect_object_copies`
    ~:121);
  - `builder_copy_dependencies` (~:172), `describe_copy_dependencies`;
  - `sector_placement::apply` :390 (decl; body ~:600-690: step 3 "no hot source");
  - `sector_placement::step` :691 (copy and inert steps ~:780-870);
  - `read_placement_rows` :44 (PH array, not a graph).
- **Purpose.** Module hierarchies named by the PH table are copied at the anchor, so every world has the
  same per-sector instances. Their scripts come along with them.
- **Pattern:**
  - every block of root `Levelinit_build` with the `Object Copy` GUID (0x3f6b0ac7, 0x47d20f78); the chosen
    one sits in a parent graph named `Copy Objects` and has output 0 linked to a block named `TT Save IC`;
  - its input 0 read raw as `CKDependencies*` (the copy words are reused);
  - hot-source check: every script of every source entity is walked for a joint block with a handle, or
    a force block with an existing controller.
- **When.** At the anchor, as a budgeted job (`place_sectors`: `PW` ~:230, `SC:3368`, CH), before the
  hash and the selection.
- **Modifies:**
  - `CopyObjects` (copies the scripts with the entities);
  - step 6: every copied entity's scripts `DeActivate` in the scene, `Activate(FALSE)`, and next-frame
    flags cleared (`note_script_write` at :847);
  - `SetObjectInitialValue(CKSaveObjectState)` (step 7);
  - attributes and groups;
  - the PH Object column rewritten.
  - The copies' scripts are then selected by name (P_ owners) like the originals.
- **Not found.** "≠ 1 Object Copy … match": a refusal, and the session ends at the anchor (`SC:3368`
  `place_sectors` false → ended).
- **As an IR query:** "blocks of GUID g in root R whose parent graph is named X and output 0 links to a
  block named Y". The copy is an "instantiate hierarchy" transform, and the IR must be read after it (or
  express it).

### A15. `unique_part_names.hpp`: rename shadowed module-part names. Class QUERY (+ entity rename).

- **Function:** `unique_part_names` `G/unique_part_names.hpp:42`.
- **Purpose.** A custom map's hidden leftovers shared names with module parts, and name lookups found the
  wrong entity. Unused duplicates are renamed `<name>_L<n>`.
- **Pattern.** No graph walk. It scans every CKParameter, CKParameterLocal and CKParameterOut of size
  `sizeof(CK_ID)` derived from CKPGUID_OBJECT, and reads each value without update. An entity is "used"
  when its id, or an ancestor's id, is referenced.
- **When.** At the anchor in all three worlds (`PW:398`, `SC:3185`, `CH:3895`).
- **Modifies:** `SetName` on 3D entities only. No script state changes.
- **Not found.** No renames. Generic.
- **As an IR query:** "the set of objects referenced by any parameter value at the anchor".

### A16. `level_intents.hpp`: Reset/Exit Level sends and the watch. Class QUERY + HOST-WRITE.

- **Functions:** `send_reset_level` `G/level_intents.hpp:56`, `send_exit_level`,
  `level_intent_watch::poll` :69.
- **Pattern.** No graph walk. It looks up the objects `Level` and `All_Balls` by name, reads Level's
  last-frame messages for the type "Reset Level", and reads the activity of the root named `Menu_Dead`.
- **When.** `poll` after every live frame on clients (H via `SC:2523`; R `CH`). The send runs on test
  switches and automation (`SC:4664`). A retail call site for the send was not found in `CH`, so that is
  not determined.
- **Modifies:** `SendMessageSingle` only.
- **Not found.** No objects or script: nothing is seen or sent.
- **As an IR:** a runtime query of root activity and messages. The send is a declared input.

### A17. `written_cells_memo.hpp`: memo of A1's `written_cells`. Class CACHE.

- **Function:** `written_cells_memo::get` `G/written_cells_memo.hpp:136`. The key comes from
  `array_reads::watch_of` / `cells_key` (`G/array_reads.hpp:456`, :511).
- **Caches** the written-cell columns. The key has three parts:
  - script ids → object pointers;
  - for every column-confined writer: the arrays its target and inputs resolve to now, and the real
    sources and constant values of its row and column pins;
  - per array: object, name, column count and types.
- **Invalidated by** any key difference, or by a host `drop()` at a new selection (`SC:3110`,
  `CH:4031`). Switch `BMMO_CELLS_MEMO` = off|on|verify, **on** when unset (:70).
- **Hosts:** R H (the binding).
- **Replacement:** with an IR fixed at the anchor, the query result is static unless a declared
  transform changes it.

### A18. `material_initial_state.hpp`. Class INIT. See Part D.

- **Function:** `save_material_initial_state` `G/material_initial_state.hpp:14`.
- It saves a material's state with CK_OBJECT_DYNAMIC set temporarily, so dynamic texture references
  survive. Used only by the trafo build (`G/trafo_sets.hpp:1024`). No script walk.

### A19. Random block replacement (随机块替换). Class TRANSFORM + HOST-WRITE.

- **Functions** (`PS`):
  - `random_block` :3243: a reimplementation of Logics' Random with the MS LCG from
    `BallanceMMOCommon/include/physics/deterministic_random.hpp`;
  - `patch_random_blocks` :3402, `install_random_block` :3683;
  - `explosion_set_position` :3579 and `patch_explosion_placement` :3595: a wrapper on the opening
    `Set Position` (GUID 0xe456e78a, 0x456789aa). It restores the piece frame and re-seeds the generator
    from the frame's registered seed;
  - `trafo_set_register` :3718, which patches the set's copies at :3752;
  - `random_reset` (seed).
- **Purpose.** Trafo explosion pieces drew from the C runtime `rand()`, which differs across runtimes.
  Only the explosion scripts are rerouted.
- **Pattern:** roots named `Ball_Explosion_Wood/Paper/Stone` (`kExplosionScripts`, ~:3400). Inside, every
  block with the Random GUID (0x0c622386, 0x1c3054f7), at any depth, and the direct children with the
  Set Position GUID.
- **When:**
  - S/H: in the headless engine's PostLoad hook manager (`BallanceMMOServer/sim/headless_engine.cpp:144`),
    after boot (:399), in the per-tick scan while loading (:433, when the hook is off or in verify mode),
    and at every anchor through `reset_session_clock` (`PS:1135-1136`, which also seeds);
  - R: at mod load and after OnLoad (`BallanceMMOClient/BallanceMMOClient.cpp:266`, :374), only with the
    open-source physics_RT bridge;
  - trafo set copies: at registration.
- **Modifies:** `CKBehavior::SetFunction` (the block's function pointer). The block's parameters and
  graph are unchanged.
- **Not found:** returns −1 when the Random prototype is not registered; 0 patched when no explosion
  script exists. Generic otherwise.
- **As an IR:** a declared block-implementation override, "Random in roots X → deterministic PRNG whose
  state is a declared input (seed per anchor and per explosion)".

---

## Part B: every `note_script_write` call site

The mechanism is one process-wide `std::atomic<uint64_t>` (`G/script_record_reuse.hpp:99-104`).
`note_script_write()` bumps it, and every cache in Part C compares it.

The only per-root alternative is `script_slots::mark(root)` (`G/script_slots.hpp:327`). Its one caller
is `place_slot_identity` (`G/proximity_union.hpp:1606`); a grep of `.mark(` across the three source
trees finds no other script-slot caller. Every row below is a **global bump** except B4's marking path.

| # | Site | What is written | When | Why | Global / per root | Hosts |
|---|---|---|---|---|---|---|
| B1 | `G/proximity_union.hpp:190` `rewire` | Unit copies added to selected roots' graphs; ObjectA and target sources swapped | Anchor and re-anchor | The selected scripts' graphs change | Global | R H S |
| B2 | `G/proximity_union.hpp:472` `place` | A non-slot body-kind identity Get Cell's output 0 latch (`SetOutputParameterObject`, propagates to destinations) | Every live and replayed tick, only when a latch names no candidate | A selected script's output is written without it running | Global | R H S |
| B3 | `G/proximity_union.hpp:923` `release` | Sources put back; frames, copies and unit copies destroyed | Session end / re-anchor | Graphs changed | Global | R H S |
| B4 | `G/proximity_union.hpp:1610` `place_slot_identity` | A slot read's Get Cell output 0 latch | Every live and replayed tick, on a stale latch | Same as B2 | **Per root** via `recorded_slots_.mark(root)` (:1606) when `BMMO_RELATCH_MARK` is on (default on), a host hooked the slot map, and `classify` found every destination under selected roots (`written_roots`). Otherwise global (the reason is kept in `relatch_reason_`) | R H S |
| B5 | `G/script_replay.hpp:2103` `restore` | Every restored script's bytes | Every rollback restore (engine) | The engine's own write. It is bumped after the restore skip has read the generation | Global | R H |
| B6 | `G/script_state.hpp:95` `sequencer_state::restore` | Sequencer output 0 / local 0 via `SetValue` | Anchor | The level-file counters are put back | Global | R H S |
| B7 | `G/script_state.hpp:335` `proximity_countdown_state::write` | TT Scaleable Proximity locals 0 and 1 via `SetValue` | Anchor (once per local written) | The level-file countdown phase is put back | Global | R H S |
| B8 | `G/sector_activation.hpp:59` `run_sector_pass` | IngameParameter [0][2]=0 and [0][1]=sector (array cells); `CKScene::Activate(Gameplay_SectorManager, TRUE)` | Each union pass: `PW:924`, `SC:3404`, `CH:5186` | The host activates the selected manager | Global | R H S |
| B9 | `G/sector_activation.hpp:185` `checkpoint_activation_hold::keep` | Execute Script input 1 re-pointed to the hold | Per frame, only when re-held | A graph write outside the restore. The root, Gameplay_Events, is not selected; the bump is conservative | Global | R H |
| B10 | `G/sector_placement.hpp:847` `sector_placement::step` | The copies' scripts deactivated, flags cleared | Anchor (placement job, per copied row) | The host stops scripts that will be selected | Global | R H S |
| B11 | `G/session_host_support.hpp:434` `manager_activations::replay` | `CKScene::Activate(script, reset)` for each recorded script activation (trafo scripts, keep-local scripts) | Replayed ticks and the live frame a rewind's end re-issues: `SC:5500`, `CH:4840` | An activation no script of this frame made | Global, once per script | R H |
| B12 | `G/session_host_support.hpp:448` same function | IngameParameter [0][1]/[0][2] and `Activate(manager, reset)` per due pass | Same as B11 | The manager re-activated by the host | Global | R H |
| B13 | `SC:4682` `--activate-script` | `CKScene::Activate(root, TRUE)` | A test switch at tick T | Host activation | Global | H |
| B14 | `CH:5982` automation `session activate` | Same | Automation | Same | Global | R |
| (test) | `BallanceMMOServer/tests/script_record_reuse_test.cpp:73` | — | Unit test | — | — | — |

Readers of the generation:

- `G/script_replay.hpp`: :1440 (capture), :2090, :2098, :2104, :2382 (restore), :3600 (slot memo);
- `G/proximity_union.hpp:418/497` (slot cells skip);
- the rollback engine, through `world.script_writes` (`S/rollback_binding_scripts.hpp:249` →
  `S/rollback.hpp:4370-4373`): a record of t−1 offered as a reuse source only when it was captured under
  the same `script_writes` and the engine's own `engine_writes_`.

### Host writes into scripts that do NOT bump the generation

For the "declared external inputs" list. None of these targets a selected root, so the generation does
not need to see them, except where noted.

- A5, A6, A8, A13 hold and `apply`/`keep` (except B9): `SetDirectSource` in Gameplay_Events,
  Event_handler and PC_* checkpoint scripts (not selected).
- A7 `depth_test` pin and `step`; A9 hold and exit IO; A11 catch-up arm/disarm: Gameplay_Ingame,
  Gameplay_Tutorial and Gameplay_Refresh (not selected).
- `sector_reset_guard::apply` (`G/sector_reset_guard.hpp:76`): `SetValue(0)` on the Script source
  parameter of two Execute Script blocks in Gameplay_Ingame. It runs per frame through the script guards
  (`SC:2374`, `CH:228`).
- A10: `run_trafo` and the trafo frame use the RC4 ledger (`trafo_part::touch` / `touch_set` /
  `set_dormant`), not the generation. `quiesce_originals` and `trafo_hold::poll` write the
  (non-selected) original trafo scripts. The build writes new copies, and `rebuild_part` resets the ledger.
- A19: `SetFunction` swaps (a function pointer, not recorded bytes).
- A3 `place`: frame positions and identity-copy cells (arrays and entities, not script bytes).
- `manager_activations::after_replayed_step`: IngameParameter cells (arrays; the record carries the cells
  separately).
- A15: entity renames.

---

## Part C: runtime caches of script state

All live in `G/script_slots.hpp` (one `script_slots` object per union, hooked into
`script_replay_hooks::slots`), `G/script_record_reuse.hpp` and `G/script_replay.hpp`. Modes are parsed
by `parse_script_reuse_mode` (`G/script_record_reuse.hpp:68`) and read once per process. **Every default
is on when unset.** Hosts: R H (captures with `reuse_request`); not the server's portable capture
(see the summary). Class: all CACHE; each would be replaced by a struct-copy snapshot/restore of the
script state.

### C1. Quiet reuse (step OPC/OPC2). Switch `BMMO_SCRIPT_REUSE` = off|on|verify, default on.

- **Code:**
  - `G/script_record_reuse.hpp:85` (switch), `reusable_root` :122;
  - `script_replay::capture` `G/script_replay.hpp:1416` (decision ~:1535-1625);
  - `copy_with_fresh_tails` :1910, `observe_roots` :1802, `root_words_of` (~:1837).
- **Caches:** nothing kept apart from the history. The capture of tick t copies a selected root's block
  from record t−1 instead of walking the graph. Force and joint tails (physics_RT state) are re-read
  fresh.
- **Valid when:**
  - the rollback engine offers record t−1, only when no engine write and no host write (generation)
    came between (`S/rollback.hpp:4256`, :4370);
  - the root is not fed (A2) and not marked (B4);
  - its activation words (id, runtime flags, in-mask, out-mask) equal t−1's and no frame flag is set;
  - the in-step walk finds the same structure (block id, parameter counts, children, delayed-link count);
    otherwise the root is walked (`walked_structure`).
- **Learns at run time:** nothing persistent; counters only (`script_reuse_totals`).

### C2. Kept source. Switch `BMMO_REUSE_KEPT` = off|on, **default on in code**.

- **Code:** `G/script_slots.hpp:128` (switch), `keep_source` :376, `kept_source` :386,
  `quiet_since_kept` :390, `track` :369, the quiet-run ledger `begin_observation` / `observe` /
  `quiet_since` (:293-313), `restored` :452, `forget` :393. Use: capture `G/script_replay.hpp:1444-1450`,
  `:1773` (keep); restore :2098 and `root_unchanged` :3695.
- **Mismatch with memory.** The memory index says BMMO_REUSE_KEPT is "off by default" (kept-source-reuse,
  a5c98aea). The code now says on. Code reported.
- **Caches:** the bytes of the script list of the last record the scripts are known to hold: the one a
  capture left, or one a restore wrote exactly. Also a per-root "quiet run" ledger: the observation
  sequence a root has been continuously quiet since.
- **Invalidated by:**
  - a generation change (`source_writes_ != writes_now`);
  - a root's run restarting (word change, frame flag, gap, backward jump, same tick again, root missing);
  - a mark;
  - a failed restore (`forget`).
- **Learns:** the runs, from every observing capture (light ones included) and every restore (`restored`).

### C3. Copy plan. Switch `BMMO_COPY_PLAN` = off|on, default on; needs C2.

- **Code:** `script_slots::plan` / `plan_part` `G/script_slots.hpp:409-417`, `plan_of` :418,
  `plan_for` :421, `plan_at_restore` :432, `keep_plan` :441; `emit_plan` `G/script_replay.hpp:1894`;
  `plan_recorder` (~:1880); use in capture ~:1572-1603.
- **Caches** per root: the copy's output cut into static bytes, plus "fresh parts". Each fresh part is a
  force or joint tail, or a slot-image section, named by block id. Later copies are emitted with no
  source and no graph walk.
- **Invalidated by:**
  - generation ≠ plan's (`gen`);
  - slot mask ≠ plan's (`mask`);
  - the root not quiet since the plan (`run`);
  - `script_slots::add` (a copy block added drops every plan);
  - `emit_plan` failing (a part's block gone or of another kind);
  - a restore keeps a plan only with the restore skip on.
- **Premise (stated in code):** every structural change of a selected root bumps the generation or goes
  through `add()` (`G/script_slots.hpp:405-408`).

### C4. Slot images and the slot memo (副本缓存). Switch `BMMO_SLOT_MEMO` = off|on|verify, default on (`G/script_slots.hpp:118`).

The term mapping 副本缓存 → slot memo is inferred: the docs grep found no such term.

- **Code:** `script_slots::copy` / `memo` (:246-259), `add` :268, `memo_refused` :344, `put_delta` /
  `get_delta` (:513/:553); `put_omitted_images` `G/script_replay.hpp:3587`, `memo_tails_current` (~:3666).
- **What it is:**
  - Slot images are a record format, not a cache. Each unit copy of an unbound slot has a BASE image
    captured at the copy step (`proximity_union.hpp:2031`, :2161). Records carry only a delta against it
    (kSectionSlotImages).
  - The memo caches, per omitted copy, its last walked image and section entry, plus the
    offset/length of its force tails.
- **Valid when:**
  - the generation equals the memo's;
  - the copy's root has been quiet since the memo;
  - every force tail re-reads identically;
  - the capture is an observing one.
  - A copy with a joint block is never memoised.
- **Invalidated by:** generation, the run, a tail change, `add()` replacing the base.

### C5. Restore skip. Switch `BMMO_RESTORE_SKIP` = off|on|verify, default on (:123).

- **Code:**
  - `arm_restore` / `quiet_now` / `restore_quiet` (`G/script_slots.hpp:352-366`, :479);
  - `script_replay::restore` :2051 (arming :2084-2092);
  - `root_unchanged` :3695, `copy_unchanged` :3852, `trafo_built_already` :3731, `restore_block` :4623.
- **What it does.** A restore leaves as they are:
  - omitted copies whose root is quiet now, whose memo is current and equals the record's image, and
    which have no delayed links;
  - roots quiet since the kept source whose recorded block equals the kept source's block (needs C2);
  - trafo scripts the RC4 ledger says are in their built state, when the record says built.
- **Caches nothing of its own.** It reads C2, C4 and C7. It is armed with the quiet set and the
  generation at the restore's start.

### C6. Restore plan. Switch `BMMO_RESTORE_PLAN` = off|on|verify, default on (:134); needs C5.

- **Code:** `plan_at_restore` (`G/script_slots.hpp:432`), `locate_parts` `G/script_replay.hpp:4583`,
  `restore_parts`, `restore_block` :4623, `trafo_plan` :4660 (a plan over a trafo script's built bytes,
  stored in `trafo_part::plans`, made at first use).
- **What it does.** For scripts the skip leaves, it puts back only the plan's fresh parts (tails, images)
  located in the record, instead of walking. A delayed link in flight refuses it.
- **Invalidated by:** the same rules as C3 at the restore's start. A trafo plan is built from built
  bytes, which never change.

### C7. Trafo held scripts and the RC4 dormant ledger (变球保持). Switch `BMMO_TRAFO_HELD` = off|on|verify, default on (:139).

The term mapping is inferred.

- **Code:**
  - `trafo_part::dormant`, `held`, `set_dormant`, `touch`, `touch_set`, `forget_all`
    (`G/script_replay.hpp:397-488`); `kTrafoDormant` :491;
  - `hold_trafo` :3763, `trafo_held_already` :3807, `listening` (~:3786);
  - capture ~:1660-1740, restore ~:2176-2240.
- **Caches** per trafo script:
  - whether it is known to hold its built state (RC4: recorded as one byte, `kTrafoDormant`);
  - otherwise a `script_slots::plan` over the block it is known to hold, made on the second consecutive
    finding (`seen`).
- **Invalidated by:**
  - any execution or next-frame flag in the trafo frame (`execute_trafo`, :2466/:2508);
  - `run_trafo`'s `touch`;
  - a set member running (`touch_set` clears the whole owner set, because shared parameters cross
    scripts);
  - a restore of other bytes;
  - a root-word guard mismatch (`held_guard`);
  - `rebuild_part`.
  - No plan is made over a script with a live PhysicsCollDetection listener.
- **Not to confuse with** `class trafo_hold` (`G/trafo_sets.hpp:1385`). That is not a cache: after each
  live frame it cancels the original trafo scripts' pending activations and predicts the explosion tick
  from the Trafo Manager's Delayer.

### C8. Slot cells skip. Switch `BMMO_SLOT_CELLS` = off|on|verify, default on (inside `place`, `G/proximity_union.hpp:~395-420`).

- It skips rewriting the slot identity cells and latches while every slot's candidate (id and name) and
  the generation match the last full pass.
- It is a write-skip cache over A3's per-tick host write.
- Related but not script state: `BMMO_LOOKUP_CACHE` (entity by name, `candidate_entity`).

Other switches in the same family:

- `BMMO_RELATCH_MARK` (B4's per-root mark, default on);
- `BMMO_LIVE_LINKS` and `BMMO_LIVE_ADDS` (`G/script_slots.hpp:146`, :154; restore behaviour, not caches);
- `BMMO_WORK_CUTS` (`G/script_record_reuse.hpp:80`; the placement name index and the headless Random
  hook, default on).

---

## Part D: CKStateChunk use

- **`G/material_initial_state.hpp:14` `save_material_initial_state`** only saves:
  `CKSaveObjectState(material)`, with `CK_OBJECT_DYNAMIC` temporarily added through `ModifyObjectFlags`
  and removed by an RAII guard. Reason: `CKStateChunk::WriteObject` would otherwise zero references to
  dynamic textures. The chunk is never parsed. It is handed to `CKScene::SetObjectInitialValue`.
- **`G/trafo_sets.hpp`** round-trips whole objects through the scene's initial-value table. Nothing
  parses chunk contents.
  - `quiesce_originals` (:469; read at :506-507): for each original piece material in the scene,
    `scene->GetObjectInitialValue(material)` → `CKReadObjectState(material, chunk)`. Undoes a fade the
    anchor interrupted. Runs at the anchor.
  - `build_trafo_set` step 6 (:1024): for every copied object except behaviours and meshes,
    `scene->SetObjectInitialValue(so, material ? save_material_initial_state(material) :
    CKSaveObjectState(o))`. Runs at set build.
  - `ensure_trafo_set` reselect (:1908-1909): `GetObjectInitialValue` + `CKReadObjectState` for every set
    object (not behaviours or meshes). Puts a reselected set back to its built state.
- **Elsewhere:**
  - `PS:3423` `restore_initial_condition` (the original piece frames and children, at the anchor and per
    explosion through `explosion_set_position`);
  - `G/sector_placement.hpp:862` (`SetObjectInitialValue(CKSaveObjectState(c))` for placement copies).
- **Script initial state never comes from a CKStateChunk.** Behaviours are skipped in the trafo IC step.
  Script initial values are taken from live parameters at level load, before scripts run:
  - `capture_trafo_reference` (`G/trafo_sets.hpp:611`: every block's non-opaque locals and outputs, plus
    IO active masks, of the 8 originals);
  - `sequencer_state::capture_new` (`G/script_state.hpp:67`);
  - `proximity_countdown_state::capture_new` (`G/script_state.hpp:217`).

  These are written back at the anchor (`restore_level_file_counters` :365) or into copies
  (`apply_trafo_reference`, via `GetWriteDataPtr`, no propagation).
  For a script compiler, the level file's chunks, or a load-time snapshot of the graphs, would be the
  natural single initial-state source replacing all three.

---

## Appendix: other hand-written graph walks/edits found (not in the requested list)

- **`G/sector_reset_guard.hpp`** (`resolve` :56, `apply` :76). Class TRANSFORM. Hosts: R (`CH:228`) and H
  (`SC:2374`). S: not used (no reference in `PW`; the server's world never resets a sector).
  - Walks Gameplay_Ingame for `Execute Script` blocks whose Script input names Gameplay_SectorManager
    (Deactivate Ball, Init Ingame/activate Scripts).
  - `SetValue(0)` on the Script source parameter, per frame (the deferred one once the sector is up).
  - No generation bump.
- **`G/script_state.hpp`** (`sequencer_state` :38, `proximity_countdown_state` :168). Class INIT.
  Hosts: R H S.
  - Finds behaviours named `Sequencer` with a `P_*` owner, and `TT Scaleable Proximity` blocks whose
    owner matches `P_` / `P?_`.
  - Captures output 0 / local 0, or locals 0 and 1, at load; restores them at the anchor (B6, B7).
- **`G/custom_map.hpp`** (`find_level_loader` :44, `arm_bml_custom_level` :88). Finds Levelinit_build /
  `Load LevelXX`, its name Op and Object Load.
  - Headless: re-points a local prefix string (no graph change).
  - Retail: sets BML+'s patch locals.
  - It is level loading, outside the session.
- **Retail-only client patches** (`BallanceMMOClient/session/`). All three are TRANSFORM, R only:
  - `menu_overlay.hpp`: re-points Script inputs of Pause/Unpause chains; sets Key Event state;
  - `menu_keys.hpp`: `SetFunction` wrappers on keyboard-reading blocks while the menu is open;
  - `own_wake_guard.hpp`: a `SetFunction` wrapper on Ball Navigation's Physics WakeUp;
  - also `BallanceMMOClient::pause_scripts_resolve` / `pause_clock_apply` (not read).
- **`G/session_host_support.hpp`** `manager_activations::record_pending` (~:372). Class QUERY. Reads
  next-frame flags of the manager and of the activation scripts after every live frame (the source of
  B11/B12).
