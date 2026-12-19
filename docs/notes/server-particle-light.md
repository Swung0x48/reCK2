# Server particle light updates (2026-12-18) — uncommitted, ready to gate

User (2026-12-18): "那什么ir的先不管了，先去除所有这些不必要的工作吧。这样服务端应该就能快非常多".

## Where the server's time goes (collision-overhaul HEAD 8e0bb572, build-agent RelWithDebInfo copy)

SimTool `--replay-session` of the four heaviest public-test server journals, sampled (sampler64.py). The
replay-only frames are excluded below: the surface signature in `capture_world_hash` and the fprintf. The
live server passes `false`, `session_runner.cpp:1920`.

- **L7**: scripts 30 %, physics 43 %, CheckIOsActivation 8 %, particles 11 %.
- **L6**: scripts 35 %, physics 40 %, CheckIOsActivation 10 %, particles 12 %.
- **L13**: scripts 43 %, physics 36 %, CheckIOsActivation 16 %, particles 11 %.

The server already runs no sound (null manager) and no rendering. Menu, sky, text and sound blocks together
are under 1 %. Particles were the only presentation item of size. The 41 % particle share measured earlier was
the x87-soft TAS Studio build, not the server.

## The change

Worktree `D:/repos/BallanceMMO-strip`, branch `strip-presentation` off collision-overhaul 8e0bb572. Nothing
is committed. The diffs are in `D:/repos/ck-engine-perf/patch/`:

- `buildingblocks_particle_light.diff`, against submodule Ballanced/Source/BuildingBlocks a9eb5d1:
  - `ParticleManager::SetBmmoLightUpdate` / `IsBmmoLightUpdate`, a per-context member, off by default.
  - `ParticleEmitter::UpdateParticlesLight`, which does UpdateParticles' life and pool arithmetic only.
  - UpdateParticles takes the light path when the flag is on, the emitter has no deflectors, and it has no
    disruption box (that one draws rand()).
- `bmmo_particle_light.diff`:
  - `physics_world::boot` sets the flag right after `headless_engine::create`. That covers server rooms and
    SimTool replay-session.
  - `cmake/BallancedHeadless.cmake` adds the TT_ParticleSystems_RT include dir, after the TT_InterfaceManager_RT
    precedent.
- Not touched: the headless client, `--tas`, and retail.

Script-visible particle state is unchanged by construction:
- births are unchanged, with every rand() draw;
- lifetime subtraction is the same operation sequence;
- deaths and pool order are the same, so GeneralParticleSystem finishes on the same frame.

The skipped work is positions, colours, sizes, angles, texture frames, the moving interactors and the entity
bbox (render or scene-graph only).

## Verification

1. **Per-tick replay journals.** SimTool before and after, built from the same tree, over the four journals,
   two rounds. `rw_same.py` reports 0 differing ticks out of 314,496 per round, on fields cores, hash, pose and
   probe_*.
2. **Script-visible particle trace (diag build, never product).** One line per particle-block call: frame,
   behaviour id, return value, outputs mask, live count, activity, emission time bits. One line per birth with
   its life bits. The seed is fixed with BMMO_DIAG_SRAND, because CKStartUp seeds the CRT generator with
   srand(time) (CKGlobals.cpp:94). That means server particle lifetimes already differ from run to run, so
   nothing synced depends on them. Light versus full traces are byte-identical on all four sessions: L6 2.4 M
   lines, L7 2.9 M, L8 8.2 M, L13 5.6 M.
   - Diag scripts: `apply_particle_trace_diag.py`, `apply_particle_birth_diag.py`, `apply_srand_diag.py`,
     `run_trace.ps1`.
3. **Bounding box (the one write the light path drops).** The full UpdateParticles ends with
   `entity->SetBoundingBox`, which sets VX_MOVEABLE_USERBOX. A diag build (`apply_bbox_diag.py`) logged, in
   RCK3dEntity:
   - every GetBoundingBox / GetBaryCenter / GetRadius call on a user-boxed entity;
   - every GetHierarchicalBox call at all.

   Over the four sessions, in full and in light mode, it logged zero calls. The trace file is created on the first
   call, so the hook did run. Readers in the level census that could in principle look: Box Box Intersection (fan,
   Gameplay_Ingame), Ray Intersection (extras), TT Scaleable Proximity, TT Simple Shadow, TT ProximityVolumeControl.
   The fan's Box Box Intersection reads entity 45275 with Hierarchy 0/1 = FALSE.
4. **Not run.** The fast gate (x64/x86/Arch builds, s24 strict replay, wire check) and LBM. The x86 and Linux
   compiles of `#include "ParticleManager.h"` in physics_world.cpp are unchecked.

## Landing (three repos)

1. A BuildingBlocks commit (Ballanced/Source/BuildingBlocks, on a9eb5d1).
2. A Ballanced commit bumping that pointer.
3. A BallanceMMO commit with the two-file diff and the submodule bump.

It also needs an engine-change number and a `docs/engine-changes.md` entry: retail behaviour by default, set only
in the server's world.

## Other numbers from the same samples

- `_NLG_Return2` is 2.8 % of all L13 samples. It is a mis-symbolised copy under CKParameter::GetValue, mostly
  ScaleableProximity's parameter reads.
- The always-on timers (VxTimeProfiler, QPC) are 0.3 % on this build.

## Gain (small)

- The particle block drops from 8.4 % to 5.9 % of all samples on L13. The light loop itself still costs 2.7 %:
  it is a memory-bound walk of the linked list.
- Replay wall time is 1.7 % lower in one round and 4.2 % lower in the other. The machine was loaded and the
  noise was large.
- Live-server-like share on L13: particles 10.8 % → 7.6 %.

## The bigger script lever: CheckIOsActivation (8–16 % of live server CPU)

- CK2 CKBehavior.cpp:2512. Every executed graph walks all of its links each call.
- Each walk clears `CKBL_OLD_TRIGGERED_THIS_FRAME` on every link and tests whether every link's in-IO is active.
- It uses file-static `g_IosToActivate` / `g_IosToDeactivate` (not thread-safe either).
- The optimisation must keep link-index order for activations and delayed-link pushes.
