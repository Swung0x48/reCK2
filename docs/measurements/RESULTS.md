# Ballanced vs ballance-tas: same TAS, same core (2026-12-18)

Machine: i7-14700KF, every run pinned to logical CPU 4 (a P-core, fixed 5.1 GHz), High priority, one process at a
time, 3 runs each, medians. Other processes on the box: ~10 % total CPU.

Builds:
- Ballanced: BallanceTASStudio's pinned BallanceMMO x87 branch `275831ae`, `build_engine.py --flavour x64soft --plain`
  (SimTool `--tas`, x64, x87-soft IVP via Bochs SoftFloat). `bal_diag.exe` = the same + diag patches
  (`patch_simtool_*.py`): sums Ballanced's own always-on per-frame timers (`ProcessTime`, `TotalBehaviorExecution`)
  and counters; `BMMO_DIAG_PROFILE=1` also turns CK profiling on for per-script times (adds overhead: shares only).
- Ballanced x86 + the original 2002 physics_RT.dll: TAS Studio store10 engine `bts-x86p2002-275831ae-*`,
  `--studio-host --batch --physics 2002` (`run_seconds`).
- ballance-tas `origin/main 990448c`, clean clone, `cargo build --release --features virtools[,runtime-profile]`;
  `replay-level ... --skip-opening --until-finish` (`--ballance-runtime` for native); loop = `host_ms`.

TAS: SR01_1_14_457_264 (= ballance-tas SR01_e51759cef1e6, same sha256), HS01_4740_1_30_344 (= HS01_fabfcbf78bb8),
HS12_9670_4_24_849 (= HS12_02b04d02b259). Every configuration reaches the finish; ballance-tas's finish frames and SR
equal the TAS Studio reference (20587 / 74439.39, 25372 / 90321.97, 65243 / 264716.66).

## Replay loop (ms)

| TAS | Ballanced x64 x87-soft | Ballanced x86 + 2002 physics | ballance-tas Virtools interpreter | ballance-tas native |
|---|---:|---:|---:|---:|
| SR01 (20 587 frames) | 1 763 | 1 096 | 4 837 | 259 |
| HS01 (25 372) | 2 295 | 1 365 | 6 230 | 319 |
| HS12 (65 243) | 11 827 | 4 700 | 21 559 | 2 396 |

## Script phase vs physics (ms)

| TAS | Ballanced CK scripts | Ballanced managers (physics etc.) | Ballanced outside Process | tas-Virtools scripts | tas-Virtools physics | tas-native scripts | tas-native physics |
|---|---:|---:|---:|---:|---:|---:|---:|
| SR01 | 691 | 750 | 318 | 4 480 | 359 | 44 | 218 |
| HS01 | 931 | 938 | 408 | 5 761 | 461 | 50 | 272 |
| HS12 | 2 878 | 7 689 | 1 041 | 18 688 | 2 941 | 171 | 2 261 |

"Outside Process" = SimTool's own per-tick work around `CKContext::Process` (e.g. a by-name `script_active` lookup
of `Gameplay_Ingame` every tick for the random-block patch), not script execution.

## How much work CK does per frame (Ballanced counters, summed per frame)

- SR01: 139 behaviour executions, 93 building-block calls, 895 link traversals per frame.
- HS12: 174, 114, 1 010 per frame.

## Where CK's script time goes (profiled, shares only)

- SR01: presentation and menu scripts (Sound_Manager, Music_Manager, Menu_Main, Gameplay_Sky, Ball_Shadow,
  extra-life animation, extra-point frame scripts) ~51 %; level loading (Levelinit_build, Loading_Manager) ~15 %;
  gameplay (Gameplay_Ingame, Energy, Events, Event_handler, modules) ~29 %; rest ~5 %.
- HS12: presentation and menu >= 49 % of the profiled total (the long tail, not split, holds more particle scripts);
  gameplay ~22 %.

# Round 2 (same day): the original 2002 game, and scripts / physics / other for every configuration

Original game: our own copy of the user's TAS Studio retail copy (Player 0.3.9, the 2002 CK2.dll (export timestamp
2002-07-24), BB DLLs and physics_RT.dll, BML+ 0.3.14, only the BTStudioIO mod), driven by
`btstudio retail play` (TAS Studio 1.11.1), rendering skipped by the mod, Player.exe pinned to the same P-core.
Every run finished at the reference frame with the reference SR. `run_s` medians: SR01 2.003, HS01 3.010, HS12 8.882 s.

Split method:
- Ballanced (both builds): `patch_ck2_diag.py` sums Ballanced CK2's own always-on per-frame timers at the end of
  every CKContext::Process (TotalBehaviorExecution = scripts; each manager's m_ProcessingTime; physics = the physics
  manager), plus the host's time around Process.
- ballance-tas: its own runtime-profile phases (scripts = run_gameplay + apply_transitions, physics = advance_physics).
- Retail: `sampler.py` (main thread suspended ~740 times/s, validated return-address chain; scripts = a frame of
  CKBehaviorManager::Execute / CKBeObject::ExecuteBehaviors / CKBehavior::Execute on the chain; physics = physics_RT.dll
  on the chain outside scripts), shares of 2 sampled runs applied to the unsampled median `run_s`.

See summary2.txt for the full numbers.
