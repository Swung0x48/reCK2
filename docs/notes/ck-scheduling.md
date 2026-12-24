# How CK executes behaviour scripts (Ballanced CK2), for a bit-exact script compiler

Read-only research, 2026-12-17. Every statement is about what **Ballanced** does at the cited line.
Retail CK2.dll (the 2002 DLL the retail client loads) is "not determined" unless evidence is cited.

## Pinned sources

- `CK2/` = `D:/repos/BallanceMMO/submodule/Ballanced/Source/CK2`, commit `18ad7610` (Swung0x48/CK2 fork, clean).
  Ballanced itself is at `c7e22e0d` (clean).
- `BB/` = `D:/repos/BallanceMMO/submodule/Ballanced/Source/BuildingBlocks`.
- `PO/` = `D:/repos/BallanceMMO/submodule/Ballanced/Source/Managers/ParameterOperations`.
- `VX/` = `D:/repos/BallanceMMO/submodule/Ballanced/Source/VxMath/include`.
- `SR` = `D:/repos/BallanceMMO/BallanceMMOCommon/include/game/script_replay.hpp` in the main checkout
  (branch collision-overhaul, HEAD `617afd17`; `script_replay.hpp` is not in the dirty set; this worktree's branch
  does not contain the file).
- SDK headers the retail mod builds against: `build/physics-e2e-20260909/windows-baseline/x86-client/out/_deps/virtools_sdk-src/Include`,
  fetched from `github.com/doyaGu/Virtools-SDK-2.1` (`BallanceMMOClient/CMakeLists.txt:56`). Its README says it is
  **reconstructed** from the 2.5 SDK plus reverse engineering of the 2.1.0.14 DLLs, by the same author as Ballanced.
  Agreement between it and Ballanced is therefore **not independent evidence** about retail. What it does show: the
  mod reads `m_BeObjects`, `m_BeObjectNextFrame`, link delays etc. out of the retail DLL's objects through this
  layout and that works in practice, so at least the **field layout** matches retail.
  `diff -w`: `CKEnums.h` identical (0 lines). The data-member declarations (regex over `m_*;` lines, sorted) are
  identical in `CKBehavior.h` (29), `CKBehaviorIO.h`, `CKBehaviorLink.h`, `CKBehaviorManager.h`, `CKParameter.h`,
  `CKParameterIn.h`, `CKParameterOut.h`, `CKParameterLocal.h`, `CKParameterOperation.h` (the only regex hit that
  differs is an inline getter body), `CKMessageManager.h`, `CKBeObject.h`, `CKSceneObjectDesc.h`; the other
  differences are `DLL_EXPORT`, extra exported methods, comments and Ballanced's helper enum
  `CK_BEHAVIORLINK_OLD_FLAGS`. The "works against retail" inference covers only the fields the mod actually reads
  from retail objects (`m_BeObjects`, `m_BeObjectNextFrame`, flags, IO bits, link delays, parameter buffers).

Evidence about how close Ballanced's scheduling is to retail (indirect): `docs/engine-changes.md` and the memory
note "collision-overhaul-determinism-status" record that the retail client (2002 CK2.dll + physics_RT built from
this submodule) and the headless engine (Ballanced CK2) replay a 2345-frame Level 1 recording bit-identically,
and the per-tick block execution traces were diffed. That covers the paths Level 1 exercises, nothing more.

---

## 1. Frame order

### 1.1 `CKContext::Process` (`CK2/src/CKContext.cpp:327-345`)

Only when `m_Playing`:

1. `ExecuteManagersPreProcess()` (`:331`, body `:1210-1226`): every manager in `m_ManagerList[PreProcess]`.
2. `currentLevel->PreProcess()` (`:335`): launches a pending next scene (`CKLevel.cpp:660-664` ->
   `LaunchScene`, which calls `BehaviorManager::RemoveAllObjects` at `CKLevel.cpp:187` and re-adds objects).
3. `m_BehaviorManager->Execute(m_TimeManager->GetLastDeltaTime())` (`:338`).
4. `ExecuteManagersPostProcess()` (`:340`, body `:1228-1238`).

Manager order inside a phase: `CKContext::BuildSortedLists` (`CKContext.cpp:1647-1679`) iterates
`m_ManagerTable` (`XHashTable<CKBaseManager*, CKGUID>`, `CKContext.h:19,272`) and inserts each manager **before the
first one with a strictly lower** `GetFunctionPriority`. Higher priority runs first; equal priorities keep the
hash table's iteration order. Priorities: default 0 (`CKBaseManager.h:11,557`); the time manager returns
`MAX_MANAGERFUNC_PRIORITY` (30000) for PreProcess only (`CKTimeManager.h:349-355`). The behaviour, message,
object and physics managers do not override it (0).

PreProcess implementers in CK2: time manager (`CKTimeManager.cpp:63`: clock, `m_DeltaTime` with min/max clamp
and time scale, `++m_MainTickCount`), behaviour manager (`CKBehaviorManager.cpp:214-222`: clears
`CKBEHAVIOR_EXECUTEDLASTFRAME` on last frame's executed list and empties it - profiling bookkeeping only), plus the
input manager (`Managers/SdlInputManager/SdlInputManager.cpp:990`).

PostProcess implementers: message manager (`CKMessageManager.cpp:280`, message delivery, see section 5), object
manager (`CKObjectManager.cpp:637`, deferred destructions), physics (`BB/physics_RT/CKIpionManager.cpp:422-427`:
`Simulate(m_TimeManager->GetLastDeltaTime())`; mask `CKIpionManager.h:109-119`), input and sound managers.
**Physics runs after all scripts of the frame.** The relative order of physics, message and object manager
PostProcess (all priority 0) is the hash-table order of their GUIDs: **not determined from source** (dump
`m_ManagerList[CKMANAGER_INDEX_PostProcess]` at run time). It decides whether a message sent from inside the
physics step is delivered this frame or next. (Memory note, not verified here: on the retail client BML+ runs
the physics step and mods' OnProcess from its own PostProcess.)

Objects destroyed while behaviours run are deferred: `Execute` sets `m_DeferDestroyObjects = TRUE`
(`CKBehaviorManager.cpp:14,73`); `CKContext::DestroyObjects` queues them (`CKContext.cpp:150-158`); they die in
`CKObjectManager::PostProcess` (`CKObjectManager.cpp:637-660`).

### 1.2 `CKBehaviorManager::Execute(delta)` (`CK2/src/CKBehaviorManager.cpp:9-75`)

1. `m_BehaviorContext.CurrentScene`, `.DeltaTime = delta` (`:15-16`). Every BB sees this shared
   `CKBehaviorContext` (`CKTypes.h:492-507`).
2. `ManageObjectsActivity()` (`:19`, body `:86-110`): applies `m_BeObjectNextFrame`
   (`XSHashTable<int, CK_ID>`, `CKBehaviorManager.h:10,79`) in its hash-iteration order: net count `< 0` ->
   `ResetExecutionTime` + `m_BeObjects.Remove(beo)`; `> 0` -> `m_BeObjects.AddIfNotHere(beo)` (appends). Net 0 does
   nothing. Then the table is cleared and, if anything was added, `SortObjects()`.
3. **Activation pass** (`:22-39`): for each object in `m_BeObjects`, for each of its scripts (count re-read each
   iteration, comment `:26`), if `ACTIVATENEXTFRAME|DEACTIVATENEXTFRAME` is set:
   `beh->Activate(ACTIVATENEXTFRAME?, RESETNEXTFRAME?)` then clear the three flags (`:31-37`). Only scripts whose
   owner is in `m_BeObjects` after step 2 are processed; others keep their flags pending.
4. **Main pass** (`:42-70`): for each object in `m_BeObjects` order: a `CKCID_CHARACTER` with automatic process runs
   `ProcessAnimation(delta)` first (`:51-56`); then `obj->ExecuteBehaviors(delta)` (`:63`).

`CKBeObject::ExecuteBehaviors` (`CK2/src/CKBeObject.cpp:16-40`): `count` is taken **once** before the loop (`:25`);
scripts run in `m_ScriptArray` order, each only if `IsActive()` **at that moment** (`:28`); return values are
ignored. If no script ran, the object (unless a character) gets `RemoveObjectNextFrame` (`:36-39`), i.e. it leaves
`m_BeObjects` at the start of the **next** frame. Consequence: an object whose last script finishes in frame N is
still executed (finding nothing active) in N+1, and is removed at the start of N+2.

### 1.3 Order of `m_BeObjects` and of scripts

- `SortObjects` = `m_BeObjects.Sort(CKBeObject::BeObjectPrioritySort)` (`CKBehaviorManager.cpp:132-134`); comparator
  `obj2->GetPriority() - obj1->GetPriority()` (`CKBeObject.cpp:964-971`) -> **descending priority**.
- `XArray::Sort` is `XDeterministicQSort` (`VX/XArray.h:841-844`), a reimplementation of the Microsoft CRT qsort
  (median of three, cutoff 8, `VX/XDeterministicSort.h:1-28`; BallanceMMO engine change #2) - an **unstable** sort.
  The whole array is re-sorted on every add (`AddObject` `:122-130`, `ManageObjectsActivity` `:107-109`,
  `CKBeObject::SetPriority` `CKBeObject.cpp:271-276`). So the relative order of equal-priority objects depends on the
  history of adds (append order = `m_BeObjectNextFrame` hash order, or scene iteration order at scene launch,
  `CKScene.cpp:569-621`) and on the qsort permutation. It is **history dependent**; a compiler must either replicate
  XArray + XSHashTable + this qsort exactly, or read the live order. SR already uses the live order
  (`SR:1245-1270`, `live_frame_order`).
- `CKLevel` has priority 32000 (`CKLevel.cpp:368`), so level scripts run first.
- A BeObject's scripts: `SortScripts` = `m_ScriptArray->BubbleSort(BehaviorPrioritySort)` (`CKBeObject.cpp:899-903`),
  bubble sort is **stable** (`VX/XArray.h:852-873`); descending priority, ties in insertion order.

### 1.4 When activation changes take effect

- `CKScene::ActivateScript(beh, TRUE, reset)` (`CKScene.cpp:277-315`), reached from `CKScene::Activate` (`:204-212`,
  used by "Activate Script" `BB/Narratives/Behaviors/ActivateScript.cpp:127,149` - which with its "Awake Object"
  setting also calls `Activate(owner, FALSE)` when the owner is inactive, `:130-135,154` - "Activate Object"
  `ActivateObject.cpp:82,98`, "Execute Script" `ExecuteScript.cpp:82`, "Attach Script" `AttachScript.cpp:109`): if this is
  the current scene, `AddObjectNextFrame(owner)` (when the owner is active in the scene or is the level), sets
  `ACTIVATENEXTFRAME` (+`RESETNEXTFRAME` if reset), clears `DEACTIVATENEXTFRAME`; if the scene flag
  `CK_SCENEOBJECT_ACTIVE` was clear, sets it and calls `CKM_BEHAVIORACTIVATESCRIPT` **synchronously**.
  Deactivation sets `DEACTIVATENEXTFRAME`, clears `ACTIVATENEXTFRAME|RESETNEXTFRAME` (so no reset), and sends
  `CKM_BEHAVIORDEACTIVATESCRIPT` synchronously if the scene flag was set.
- The flags are applied in the activation pass of the **next** `Execute` (1.2 step 3), before any script of that
  frame runs, regardless of where in frame N the request was made.
- `CKBehavior::Activate(active, reset)` (`CKBehavior.cpp:1204-1211`): `Reset()` if `reset` **or** `m_Flags == 0`;
  then sets/clears `CKBEHAVIOR_ACTIVE`. It does not touch inputs except through `Reset()`.
- `CKBehavior::Reset()` (`CKBehavior.cpp:2222-2276`): every graph link `m_ActivationDelay = m_InitialActivationDelay`;
  clears `IN_DELAYED_LIST` on the delayed list and empties it; every sub-behaviour: clear `ACTIVE` and `Reset()`
  recursively; deactivates all own inputs and outputs; sets `LAUNCHEDONCE`, clears
  `WAITSFORMESSAGE|RESETNEXTFRAME|DEACTIVATENEXTFRAME|ACTIVATENEXTFRAME`; **a script activates its input 0**
  (`:2274-2275`). `Reset()` sends no callback.
- Activation without reset of a finished script (no active sub, no active input) does nothing: its next Execute
  finds an empty stack and `CheckBehaviorActivity` clears `ACTIVE` again.
- `CKScene::ActivateBeObject` (`CKScene.cpp:224-275`) only changes object membership (+1/-1 next frame) and sends
  ACTIVATESCRIPT/DEACTIVATESCRIPT to all its scripts; it does not set script flags.
- Scene launch (`CKScene::Init`, `CKScene.cpp:556-621`) clears the three next-frame flags and calls
  `beh->Activate(sceneActive, reset)` **immediately**, and `AddObject` (immediate sort) for active objects.
  `CKLevel::ActivateAllScript` (`CKLevel.cpp:603-646`) does `Activate(TRUE, TRUE)` on all scripts then
  `LaunchScene`.

### 1.5 Execution and activation outside the scheduler (grep of all `BB/`)

- **"Call Script"** (`BB/Narratives/Behaviors/CallScript.cpp:62-118`) runs another script **synchronously inside the
  calling block**: optional `script->Activate(FALSE, TRUE)` (reset), then either loops `script->Execute(delta)` until
  the script is inactive, it returns `CKBR_INFINITELOOP`, or `maxIteration + 1` calls (each case ends with
  `Activate(FALSE, FALSE)`), or runs one `Execute` and deactivates it (`:109-113`). This bypasses `m_BeObjects`, the
  activation pass and the owner's script order.
- **Physics callbacks**: `CKIpionManager::Simulate` (`BB/physics_RT/CKIpionManager.cpp:960-990`) runs the PreSimulate
  callback queue, the IVP step, the contact manager and the PostSimulate queue, all inside physics PostProcess
  (`PhysicsCallback.cpp:87-140`). The collision-detection block's IVP listener writes its output parameters with
  `SetOutputParameterValue` (so destinations update) and **activates its output 0 during the physics step**
  (`BB/physics_RT/Behaviors/PhysicsCollisionDetection.cpp:172-188`); that output propagates at the graph's next
  `CheckIOsActivation`, i.e. in frame N+1. physics_RT contains no `SendMessage` call (grep), so the undetermined
  PostProcess order of physics vs message manager does not affect physics-originated messages.
- Blocks that activate their own outputs from manager or listener callbacks outside their execution
  (e.g. `BB/Grids/FollowProblem.cpp:218-487`) follow the same rule: propagation at the next `CheckIOsActivation`.
- Blocks that deactivate other scripts or objects directly: `BB/TT_Gravity_RT/Behaviors/Extra.cpp:197,207,315,331`
  (`scene->DeActivate`, next-frame flag path of 1.4).

---

## 2. Graph execution

### 2.1 `CKBehavior::Execute` (`CK2/src/CKBehavior.cpp:345-395`)

- Building block (`CKBEHAVIOR_USEFUNCTION`): `ExecuteFunction()` (`:359-360`).
- Graph:
  1. `CheckIOsActivation()` (`:362`, body `:2512-2589`).
  2. Loop (`:367-384`): while `m_BehaviorIteratorIndex > 0`: pop the top of `m_BehaviorIterators`
     (`--index`, `:375-376`), clear its `CKBEHAVIOR_RESERVED0` (`:378`), `sub->Execute(delta)` (`:380`, **return value
     ignored**; the popped block runs **whatever its `ACTIVE` flag is by then** - no re-check), then
     `FindNextBehaviorsToExecute(sub)` (`:383`).
  3. `CheckBehaviorActivity()` (`:385`, body `:2591-2647`).

### 2.2 `CheckIOsActivation` (`:2512-2589`) - frame-start propagation

1. For each link in `m_SubBehaviorLinks` **in list order** (`:2523`): clear `CKBL_OLD_TRIGGERED_THIS_FRAME`; if its
   source IO (`m_InIO`) is active: remember the source for deactivation; set TRIGGERED; if
   `m_InitialActivationDelay != 0`: if `m_ActivationDelay == 0` set it to the initial value, and if not
   `IN_DELAYED_LIST` set that bit and append to `m_GraphData->m_Links` (`:2537-2545`); else remember the target IO
   (`:2547`).
2. Deactivate all remembered sources (`:2553-2557`), **then** activate all remembered targets; a target of type IN
   sets its owner `ACTIVE` (`:2559-2570`). Sources active at frame start are: the graph's own inputs (activated by
   the parent's propagation, or input 0 of a script by `Reset`), and sub-behaviour outputs left active between frames
   (a message delivery, section 5; a delayed link into nothing executed; a BB that activated an output outside its
   own execution).
3. Build the stack: `index = 0`; for `k = count-1 .. 0` push `m_SubBehaviors[k]` if `ACTIVE` (and not the graph
   itself), setting `RESERVED0` (`:2580-2588`). So `m_SubBehaviors[0]` is on top and runs first: the initial order is
   `m_SubBehaviors` order.

`m_SubBehaviors` is kept sorted by `BehaviorPrioritySort` (descending priority, `:2907-2921`) with
`XObjectPointerArray::Sort` = the unstable qsort, at `AddSubBehavior` (`:1245`), `SortSubs` (`:2392-2395`, called by
`SetPriority` `:1404-1416` and `HierarchyPostLoad` `:2894`). Ties: whatever the file order plus qsort leaves. Read the
live order after load.

### 2.3 `FindNextBehaviorsToExecute(beh)` (`:2699-2768`) - same-frame propagation

For each output of the just-executed `beh` **in `m_OutputArray` order** that is active: deactivate it (`:2711`);
for each link in that IO's `m_Links` (order = order of `SetInBehaviorIO`/`PostLoad` `AddIfNotHere`,
`CKBehaviorLink.cpp:9-19,98-103`): set TRIGGERED; delayed link -> same queueing as in 2.2 (`:2723-2731`); delay 0 ->
activate the target IO (`:2737`); if the target is an IN of another sub-behaviour: set its `ACTIVE`; if it is not
already queued (`RESERVED0` clear) insert it into the stack (`:2740-2763`):

```
insertPos = index-1; while (insertPos >= 0 && prio < stack[insertPos].prio) --insertPos;
insert at insertPos+1   // above the first entry (from the top) with priority <= its own
```

Consequences that a compiler must reproduce:
- Among equal priorities the **most recently activated block runs next** (LIFO, depth first). If output 0 links to A
  and output 1 to B (same priority), **B runs before A**; two links from one output fire in link-list order, so the
  later link's target runs first.
- A higher-priority pending block still runs before a newly triggered lower-priority one.
- A block already queued is not queued twice (its position is kept; the newly activated input is just set).
- A block that already ran this frame has `RESERVED0` cleared, so a new trigger queues it again: **a block can run
  several times per frame**.
- Outputs of *other* blocks activated during `beh`'s execution are not looked at here; they propagate at the next
  frame's `CheckIOsActivation` (one-frame delay).
- A link into the graph's own output (type OUT) only activates that IO; the parent picks it up in its own
  `FindNextBehaviorsToExecute(graph)` right after this graph's `Execute` returns, **in the same frame**.

### 2.4 Loop limit

`iterationCount` is per graph per `Execute` call; the test `iterationCount > maxIterations` comes **before** the
increment (`:368-373`), so at most `maxIterations + 1` pops run, then `WarnInfiniteLoop()` (console message,
`:2460-2470`) and `retVal = CKBR_INFINITELOOP`, break. Remaining stack entries are abandoned with `RESERVED0` still
set; `CheckBehaviorActivity` still runs. The stack index is reset at the next `CheckIOsActivation`, but those blocks'
`RESERVED0` is only cleared when they are popped again, so a block left queued and **not** active next frame will
not be queued by `FindNextBehaviorsToExecute` until something re-pushes it via `CheckIOsActivation` (Ballanced
behaviour; edge case). `maxIterations = m_BehaviorMaxIteration`, default 8000 (`CKBehaviorManager.cpp:249`), loaded
from the file's manager chunk if present (`:192-202`; the chunk is only saved when it differs from 8000, `:181-183`).
BallanceMMO never sets it (grep), but Ballance's files do: the S8 oracle trace reads a value other than 8000 after the
level loads (its `max_iteration` line, docs/spec/oracle-trace.md section 3), so a replay takes it from there.

### 2.5 `CheckBehaviorActivity` (`:2591-2647`) - end-of-graph delayed links and activity

1. Every link in the delayed list `m_Links` (list order): set TRIGGERED; `m_ActivationDelay -= 1`; if still `> 0`
   keep it; else set delay 0, clear `IN_DELAYED_LIST`, set the **target IO's owner `ACTIVE`** (no IN/OUT check) and
   activate the target IO (`:2594-2616`). The kept links replace the list (`:2618-2622`).
2. Clear the graph's `ACTIVE`; set it again if the delayed list is non-empty, or any sub-behaviour has `ACTIVE` or
   `WAITSFORMESSAGE` (`:2624-2637`). Otherwise, for a script, clear `CK_SCENEOBJECT_ACTIVE` in the current scene's
   descriptor (`m_Global`, `:2639-2646`).

### 2.6 Activation delay semantics (all Ballanced)

- Storage: `CKBehaviorLink::m_ActivationDelay` (short, the countdown) and `m_InitialActivationDelay` (short),
  `m_OldFlags` bit 1 `IN_DELAYED_LIST`, bit 2 `TRIGGERED_THIS_FRAME` (`CKBehaviorLink.h:8-15,145-147`); membership in
  the owning graph's `BehaviorGraphData::m_Links` (`CKBehavior.h:37-45`). Both delays are saved in the file
  (`CKBehaviorLink.cpp:43-52,77-80`); the constructor sets both to 1 (`:29-35`); `Reset` sets countdown = initial.
- Delay 0: target activated immediately; a target block runs **this frame** (2.3).
- Delay d >= 1: queued; the countdown drops by 1 at the end of **every Execute of the owning graph**; the target IO is
  activated when it reaches 0, and a target block runs at the next Execute of the graph. If the graph executes once per
  frame: triggered in frame N -> target block runs in frame N+d. A delay-1 link is therefore never in flight between
  frames (it fires at the end of the same Execute).
- **The countdown is per graph Execute, not per frame**: a graph re-triggered and executed twice in one frame
  decrements twice; a graph not executed (parent inactive, script deactivated without reset) freezes its countdowns.
  The graph keeps itself `ACTIVE` while links are in flight (2.5), so normally it executes every frame its parent does.
- A trigger while the link is in flight is **swallowed**: the countdown is not restarted (`if (!GetActivationDelay())`,
  `:2538,2724`) and the list is not appended twice.
- `TRIGGERED_THIS_FRAME` is written but never read in CK2 (grep); `CKBEHAVIORLINK_ACTIVATEDLASTFRAME`
  (`CKEnums.h:55`) is unused in Ballanced.
- `TRIGGERED_THIS_FRAME` and the list order do not affect outcomes: firing only sets bits.

### 2.7 Building-block return value

`ExecuteFunction` (`:2649-2697`): if the block has no function (`m_BlockData` or `m_Function` null, e.g. a BB whose
plugin is missing in one engine) it returns `CKBR_GENERICERROR` **before** the `ACTIVE` clear (`:2650-2651`), so such
a block stays active for ever and keeps its graph alive. Otherwise it sets `m_BehaviorContext.Behavior` and calls the
function; on MSVC inside `__try`, an
SEH exception prints an error and is treated as `CKBR_OK` (`:2663-2681`). Then **only bit 0 matters**:
`if (!(result & CKBR_ACTIVATENEXTFRAME)) m_Flags &= ~CKBEHAVIOR_ACTIVE` (`:2692-2694`). `CKBR_ACTIVATENEXTFRAME`
(=1) keeps the block active, so it is pushed by next frame's `CheckIOsActivation` and runs again. Every other value
(`CKBR_OK`, `CKBR_BREAK`=10, error codes `0xA00x`, `CKBR_INFINITELOOP`=8; `CKEnums.h:390-401`) deactivates it; the
graph ignores return values (`:380`) and so does `ExecuteBehaviors`; `CKBR_BREAK` has no effect outside the debugger.
A **building block's** input IOs are **not** cleared by the engine: a BB that does not `ActivateInput(i, FALSE)` leaves
its input active (observable by the BB next time). A **graph's** own input that is the source of at least one link
is cleared by the graph's `CheckIOsActivation` (`:2553-2557`). The SDK comment on `CKBR_OK` says "Behavior is deactivated unless one of its inputs
is active" (`CKEnums.h:390`); Ballanced deactivates unconditionally. Retail: **not determined** (see 8).

### 2.8 IO state

`CKBehaviorIO` active bit = `CK_BEHAVIORIO_ACTIVE` (0x40000000) in `CKObject::m_ObjectFlags`
(`CKBehaviorIO.h:55-69`, `CKEnums.h:47-49`); IO links list `m_Links` (links whose source is this IO).

### 2.9 Flags that change execution (`CKEnums.h:308-337`)

| Flag | Effect in Ballanced |
|---|---|
| `ACTIVE` 0x1 | block/graph is pushed by `CheckIOsActivation`; script runs in `ExecuteBehaviors` |
| `USEFUNCTION` 0x8 | BB vs graph (`:359`) |
| `WAITSFORMESSAGE` 0x40 | keeps the parent graph active (`:2633`); gates output activation on delivery (`CKMessageManager.cpp:387`); set by `RegisterWait` (`:116`), cleared by delivery (`:394`), `UnRegisterWait` (`:178-179`), `Reset` |
| `RESERVED0` 0x100000 | "queued in the iterator stack" (transient) |
| `EXECUTEDLASTFRAME` 0x200000 | profiling list only, never read for decisions |
| `DEACTIVATENEXTFRAME` / `ACTIVATENEXTFRAME` / `RESETNEXTFRAME` | applied by the activation pass, scripts only (1.2, 1.4) |
| `SCRIPT` 0x2 | `Reset` activates input 0; `CheckBehaviorActivity` clears scene flag |
| `LOCKED` 0x20000000 | edit/copy only (`CKBeObject.cpp:706,778`); no effect on execution |
| `LAUNCHEDONCE` 0x80000000 | set by `Reset`; read only as part of the whole word, by `Activate`, which resets first when the word is 0 |
| `PRIORITY` 0x4, `COMPATIBLECLASSID` 0x10 | file-format markers only |

Priority is the `m_Priority` field (sort key of scripts, sub-behaviours, stack insertion).

---

## 3. Parameters

- **Input read** (`CKParameterIn.h:61-160`): `GetValue`/`GetReadDataPtr` go to `GetRealSource()`: the direct source
  `m_OutSource` if not `CK_PARAMETERIN_SHARED`, else follow `m_InShared` (an input of the enclosing behaviour) until a
  non-shared input, whose `m_OutSource` is returned (Ballanced adds cycle detection, `:123-160`). Then the source's
  `GetValue(buf, update=TRUE)` / `GetReadDataPtr(update=TRUE)` (defaults, `CKParameter.h:33,42`, `CKParameterOut.h:52,55`).
  `CKBehavior::GetInputParameterValue/ReadDataPtr/Object` and `GetTarget` all take this path
  (`CKBehavior.cpp:853-880,136-154`).
- **Parameter operations are pull-evaluated on every read, no cache**: `CKParameterOut::GetValue/GetReadDataPtr/GetStringValue`
  call `Update()` when `update && (m_ObjectFlags & CK_PARAMETEROUT_PARAMOP)` (`CKParameterOut.cpp:9-14,35-46`);
  `Update()` runs the owning operation's `DoOperation()` (`:327-335`). `DoOperation` (`CKParameterOperation.cpp:16-49`)
  calls the function (with inputs swapped if bound in reverse, `:35-39`), then `m_Out->DataChanged()` - so **a read
  of an op output also writes that output's destinations** (copy into each, in `m_Destinations` order). Op functions
  read their inputs the same way (`PO/ParameterOperationFunctions.cpp:23-52`: `GetRealSource()->GetReadDataPtr(TRUE)`),
  so chains recurse. **The number and order of reads matters**: e.g. `CKFloatRandomFloatFloat` reads p1 twice
  (`PO/...:301-316`), and each read of an input fed by a random or per-second op re-runs it (`rand()`,
  `GetLastDeltaTime`, `PO/...:198,312,1217,1730,2429-2431,3902`). A BB that reads an input twice runs its op chain
  twice.
- Ops are **not** run per frame or on activation: the graph's `m_Operations` list is iterated only at load
  (`HierarchyPostLoad` -> `op->Update()`, `CKBehavior.cpp:2896-2903`, which only rebinds the function,
  `CKParameterOperation.cpp:80-120`). An op whose output nobody reads never runs. If an op has no function, `DoOperation`
  copies In1 to Out and returns (`:17-22`).
- **Reading without update**: `GetValue(buf, FALSE)` / `GetReadDataPtr(FALSE)` returns the op output's stored bytes
  from its last evaluation (SR's capture uses `GetReadDataPtr(FALSE)`, `SR:3445`).
- **Write propagation**: `CKParameterOut::SetValue` and `CopyValue` call `DataChanged()` (`CKParameterOut.cpp:16-33`),
  which `CopyValue(this, FALSE)` into every `m_Destinations` entry in list order (`:49-56`); a destination that is itself
  a `CKParameterOut` propagates further. `GetWriteDataPtr()` does **not** propagate (`CKParameter.cpp:77-79`): BBs that
  write through the pointer must call `DataChanged` themselves or destinations go stale. `CKParameterLocal` derives
  from `CKParameter` (`CKParameterLocal.h:22`): it can be a destination, it has none itself, and its `SetValue` does not
  propagate.
- **"This" parameters** (`CKParameterLocal.cpp:10-46`): a local flagged `CK_PARAMETERIN_THIS` holds its owner
  BeObject's ID, written at `SetOwner`; `SetValue`/`CopyValue`/`GetWriteDataPtr` refuse (`:55-80`).
- **Settings vs state**: `IsLocalParameterSetting` (`CKBehavior.cpp:1186-1202`): prototype local of type 3, or the
  `CK_PARAMETEROUT_SETTINGS` flag. Settings are edit-time constants by convention; nothing in CK2 stops a BB writing
  them. Non-setting locals are the BBs' run-time state (counters, timers, pointers).
- `CK_PARAMETERIN_DISABLED` (`CKEnums.h:40`) is just a flag the BB may test (`IsInputParameterEnabled`).

---

## 4. Behaviour callbacks

Gate: `CallCallbackFunction` (`CKBehavior.cpp:273-318`) maps the message to a `CKCB_*` bit through the table at
`:275-295` and calls the BB's callback only if `m_BlockData->m_CallbackMask` (copied from the prototype,
`:553-557`) has that bit; it sets `m_BehaviorContext.CallbackMessage/CallbackArg/Behavior` first. Graphs have no
callback; `CallSubBehaviorsCallbackFunction` (`:320-339`) recurses depth-first in `m_SubBehaviors` order.
Note `CKCB_BEHAVIORRESET` and `CKCB_BEHAVIORREADSTATE` are both 0x1000 (`CKEnums.h:359,364`), so a mask for either
receives both; `CKCB_BEHAVIORPPR` = 0x130 (`:372`) contains PAUSE, RESUME and POSTSAVE (0x100), **not** RESET.

| Message | Sent by (Ballanced) | When |
|---|---|---|
| RESET (9) | `CKContext::Reset` -> `WarnAllBehaviors` (`CKContext.cpp:275`) | engine reset only. **Not** sent by `CKBehavior::Reset`, by activation with reset, or by scene launch |
| PAUSE (5) / RESUME (6) | `CKBehaviorManager::OnCKPause/OnCKPlay` -> `WarnAllBehaviors` (`CKBehaviorManager.cpp:204-212`) | `CKContext::Pause` / every `CKContext::Play` (`CKContext.cpp:235-262`) |
| ACTIVATESCRIPT (16) | `CKScene::ActivateScript` (`CKScene.cpp:296`), `ActivateBeObject` (`:253`) | synchronously, when the scene flag goes from clear to set, current scene only |
| DEACTIVATESCRIPT (17) | `CKScene.cpp:268,308` | synchronously, flag set -> clear |
| NEWSCENE (15) | `CKLevel::LaunchScene` -> `WarnAllBehaviors` (`CKLevel.cpp:208`) | every scene launch, after `Init` |
| ATTACH (3) / DETACH (4) | `CKBehavior::SetOwner(owner, TRUE)` (`:1431-1454`, rollback on failure `:1467-1483`); DETACH also in delete-mode dependencies (`:2063-2065`) and `CKObjectManager.cpp:149` (clear-all); ATTACH after copy remap (`:2143-2145`) | owner change, deletion, copy |
| LOAD (11) | `CKFile.cpp:1704` | after a file load, per loaded behaviour |
| READSTATE (14) | `CKBehavior::Load(chunk, nullptr)` (`:1801`) | any in-memory state load, e.g. scene initial values (`CKScene.cpp:595-596`) |
| PRESAVE (1) / POSTSAVE (10) | `CKFile.cpp:898,1055` | file save |
| EDITED (12) / SETTINGSEDITED (13) | `NotifyEdition/NotifySettingsEdition` (`:1506-1512`) | editor only |
| CREATE (7), DELETE (2), RESETINBREAKPOINT (18) | **no send site in Ballanced** | - |

`WarnAllBehaviors` (`CKContext.cpp:1499-1516`) walks the CKCID_BEHAVIOR class list in its order and calls every
behaviour **that has an owner**, active or not, in any scene.

Typical BB reactions (count of `case CKM_BEHAVIOR*:` labels in `BB/`, an upper bound on what is delivered since the
mask decides): LOAD 132, EDITED 79, SETTINGSEDITED 71, ATTACH 61, CREATE 57, RESET 50, DETACH 48, DELETE 44,
PAUSE 28, NEWSCENE 28, DEACTIVATESCRIPT 30, RESUME 24, ACTIVATESCRIPT 22, READSTATE 9, PRESAVE 7, POSTSAVE 5.
Run-time relevant: ACTIVATESCRIPT/DEACTIVATESCRIPT (state setup/teardown at script (de)activation, e.g.
particle blocks), RESET, PAUSE/RESUME, NEWSCENE, ATTACH/DETACH (resource creation/release, e.g. physics blocks).
Callbacks run outside the scheduler and can write locals, activate IOs and create objects.

---

## 5. Messages (`CK2/src/CKMessageManager.cpp`)

- `SendMessage*` (`:58-108`) only appends to `m_ReceivedMsgThisFrame`. **Nothing is delivered during behaviour
  execution.**
- Delivery happens in `CKMessageManager::PostProcess` (`:280-419`), i.e. after all scripts of the frame (and before or
  after physics, see 1.1):
  1. clears `m_LastFrameMessages` of every object delivered to last frame (`:282-290`);
  2. for each message in send order: broadcast -> every object of every class id derived from the target class, class
     ids ascending, each class list in order (`:307-327`); single/group -> the recipient (recursing into groups and
     body parts, `:508-534`). An object gets the message in `m_LastFrameMessages` only if
     `IsWaitingForMessages()` (`m_Waiting > 0`, `CKBeObject.cpp:288-299`) and it is active in the current scene
     (`:513-516`);
  3. then the type's waiting list (registration order): every entry whose BeObject matches (broadcast: class; single:
     same object; group: same object, member of the group, or the character of a body part) gets the message, its
     output is activated **if the behaviour still has `WAITSFORMESSAGE`**, the flag is cleared, and the entry is
     removed (one message per registration) (`:337-403`);
  4. releases all messages.
- "Wait Message" (`BB/Logics/Behaviors/WaitMes.cpp:64-96`): input 0 -> `RegisterWait(msg, beh, 0, owner)`, returns
  `CKBR_OK` (block inactive; `WAITSFORMESSAGE` keeps the graph alive). Message sent in frame N -> output 0 activated in
  N's PostProcess -> propagated by the graph's `CheckIOsActivation` in N+1 -> delay-0 successors run in N+1.
- Other receivers ("Check For Message", "Get Message Data", "Switch On Message", character controllers) read
  `GetLastFrameMessage` during N+1; they mark the object waiting with `SetAsWaitingForMessages`
  (`BB/Logics/Behaviors/CheckForMessage.cpp:56`).
- Edge: `Reset()` clears `WAITSFORMESSAGE` but not the waiting-list entry; a later delivery then removes the entry
  without activating the output. `CKMessageManager::OnCKReset` (`:421-447`) empties all lists.

---

## 6. Mutable state inventory and the existing capture

SR records, per **selected** script only (`select`, `SR:1204-1243`: mechanism scripts, `Gameplay_SectorManager`,
trafo scripts), a pre-order walk of every block (`capture_behavior`, `SR:3553-3577`): flags `& kRuntimeFlags`
(`SR:354-356`: ACTIVE, ACTIVATENEXTFRAME, DEACTIVATENEXTFRAME, RESETNEXTFRAME, LAUNCHEDONCE), input and output active
masks (first 32 IOs only, `SR:3881-3895`), raw bytes of every local and output parameter except "opaque" types
(POINTER, OBJECTARRAY, VOIDBUF, 2DCURVE, `SR:3420-3423,3442-3451`), the force/joint block tails, and the countdown
of every link with initial delay > 1 (`SR:3944-3953`). Restore writes them back through the public API
(`restore_behavior`, `SR:4695-4800`); a recorded in-flight link is re-armed by setting the countdown and activating
its **source output** so the next `CheckIOsActivation` queues it (counted as inexact, `SR:4763-4776`).

| State | Where | Changes at run time | Captured by SR |
|---|---|---|---|
| `CKBehavior::m_Flags` ACTIVE / ACTIVATE-, DEACTIVATE-, RESETNEXTFRAME / LAUNCHEDONCE | `CKBehavior.h:426` | yes | yes |
| `m_Flags` WAITSFORMESSAGE | same | yes | **no** |
| `m_Flags` RESERVED0 | same | within a frame; stale after a loop-limit break | no (transient) |
| `m_Flags` EXECUTEDLASTFRAME | same | yes, never read | no (irrelevant) |
| `m_Priority` | `:425` | only via `SetPriority` (re-sorts) | no |
| `m_Owner`, `m_InputTargetParam` | `:417,431` | rare (`SetOwner`, `UseTarget`) | no |
| `m_LastExecutionTime` | `:430` | profiling | no (irrelevant) |
| input/output IO active bits | IO `m_ObjectFlags` | yes | yes (<= 32 per block) |
| link `m_ActivationDelay` | `CKBehaviorLink.h:145` | yes | only links with initial delay > 1 (delay 1 never pending between frames, 2.6) |
| link `m_OldFlags` IN_DELAYED_LIST + graph `m_Links` membership | link / `BehaviorGraphData` | yes | not directly; implied by `0 < delay < initial` and re-armed via the source output |
| graph `m_BehaviorIterators/Index` | `CKBehavior.h:43-45` | within a frame | no (transient) |
| `m_SubBehaviors` order, `m_SubBehaviorLinks` order, IO `m_Links` order | graph / IO | only at load / edit / `SetPriority` | no (static) |
| local parameter values | `CKParameter::m_Buffer` | yes (BB state) | yes, except opaque types |
| BB output parameter values | same | yes | yes, except opaque types |
| paramop output values (`m_Out`, not in any behaviour's arrays) | op-owned `CKParameterOut` | on every read | **no** (only matters if read with `update=FALSE`) |
| `CKParameterIn` source / shared / DISABLED flag | `CKParameterIn.h:265-271` | rare (BB re-plugging, `EnableInputParameter`) | no |
| attribute parameters of BeObjects | `CKBeObject::m_Attributes` | yes (attribute BBs) | not in the script walk (not determined elsewhere) |
| CKDataArray cells | data arrays | yes | some written columns (`SR:295-330,2008-2020`); scope not determined here |
| `CKBeObject::m_ScriptArray` order | `CKBeObject.h:165` | add/remove/priority | no (static in practice) |
| `CKBeObject::m_Priority` | `:168` | `SetPriority` | no |
| `CKBeObject::m_Waiting`, `m_LastFrameMessages` | `:166-167` | yes | **no** |
| `CKBehaviorManager::m_BeObjects` (membership and order) | `CKBehaviorManager.h:78` | yes | membership reconciled and the live order used (`SR:676-900,1245-1270`), not stored as such |
| `m_BeObjectNextFrame` | `:79` | yes | adjusted by the restore ledger (`SR:780-900`) |
| `m_Behaviors`, `m_CurrentBehavior` | `:77,80` | profiling / transient | no (irrelevant) |
| `m_BehaviorMaxIteration` | `:81` | load only | no |
| scene descriptor `CK_SCENEOBJECT_ACTIVE` per script/object | `CKSceneObjectDesc` | yes (activation, script end) | set/taken back around re-registration (`SR:676-700,882-888`), not recorded |
| message manager: waiting lists, `m_ReceivedMsgThisFrame`, `m_LastFrameObjects` | `CKMessageManager.h:114-117` | yes | **no** (grep over BallanceMMOClient/Server/Common finds no capture) |
| CRT `rand()` state | C runtime | yes | not in SR; `physics/physics_state.hpp:368` mentions rand for specific blocks; the Random block's function is replaced at run time (`docs/engine-changes.md:1700-1707`) |
| `CKBehaviorContext` (shared) | `CKContext::m_BehaviorContext` | each call | n/a (inputs, see 7) |
| `BehaviorBlockData::m_Function` | `CKBehavior.h:7-14` | static after load, except BallanceMMO replaces the Random block's function at run time (`install_random_block`, `docs/engine-changes.md:1700-1707`) | no |
| `m_BlockData` `m_Callback`, `m_CallbackMask`, `m_CallbackArg`, `m_Guid`, `m_Version` | same | static after load (`InitFctPtrFromPrototype`, `CKBehavior.cpp:553-557`) | no (static) |
| the five arrays `m_InputArray`, `m_OutputArray`, `m_InParameter`, `m_OutParameter`, `m_LocalParameter` | `CKBehavior.h:419-423` | only for blocks flagged `CKBEHAVIOR_INTERNALLYCREATED*` (`CKEnums.h:330-334`) or by edits; which Ballance blocks do so at run time: not determined | counts are checked on restore (`SR:4709-4714`), contents not |
| `m_CompatibleClassID`, `m_BehParent`, `m_InterfaceChunk` | `CKBehavior.h:418,424,427` | edit/attach only | no (static) |
| `CKParameter::m_Size`, `m_ParamType`, `m_Owner` | `CKParameter.h` (SDK `:114-122`) | `m_Size` with strings and `SetValue(buf, size)` (`CKParameter.cpp:29-35`); type via `SetType` (rare) | size handled for strings by restore (`SR:3462-3470`); type no |
| `CKParameterOut::m_Destinations` | `CKParameterOut.h` (SDK `:110`) | edit only | no (static) |
| `CKBehaviorLink::m_InIO`, `m_OutIO`, `m_InitialActivationDelay`; `CKBehaviorIO::m_OwnerBehavior`, `m_Links` | link / IO | edit only | no (static) |
| `CKParameterOperation` `m_In1`, `m_In2`, `m_Out`, `m_Owner`, `m_OperationGuid`, `m_OperationFunction`, `m_HasOperationFunction` | `CKParameterOperation.h` (SDK `:152-158`) | static after load (`Update` at `HierarchyPostLoad`) | no (static); its output **value** see above |

---

## 7. Dependencies outside the graph

- **Time**: `behcontext.DeltaTime` = `TimeManager::GetLastDeltaTime()` at `Process` (clamped and scaled,
  `CKTimeManager.cpp:89-101`); BBs also call `GetLastDeltaTime`, `GetTime`, `GetAbsoluteTime` (56 BB files use
  DeltaTime; e.g. `BB/Logics/Behaviors/Chrono.cpp`, `TimeBezierInterpolator.cpp`); paramops "per second" use
  `GetLastDeltaTime() * 0.001f` (`PO/...:198`, `:2202`).
- **Random**: CRT `rand()` in the Random/RandomSwitch BBs (`BB/Logics/Behaviors/Random.cpp:101-174`), particle emitters,
  noise/explode modifiers, and paramops (`PO/...:312,1217,1730,2429-2431,3902`). Op re-evaluation per read multiplies
  calls (3). Whether retail's DLLs share one CRT `rand` state: **not determined**.
- **Hash / id order**: `m_BeObjects` tie order (1.3); manager order within a priority (1.1); `m_BeObjectNextFrame`
  iteration; scene object iteration (`CKSceneObjectIterator` over the scene's descriptor hash, `CKScene.h:36-47`) at
  scene launch and `ActivateAllScript`; `WarnAllBehaviors` and broadcast delivery follow class-list order; name lookups
  (`GetObjectByName*`, 21 BB files). Whether Ballanced's `XHashTable`/`XSHashTable` iterate in the same order as the
  templates compiled into the 2002 CK2.dll: **not determined**.
- **Input**: input-manager state polled in its PreProcess (keyboard/mouse/joystick BBs, `BB/Controllers/...`).
- **Render**: 96 BB files touch the render context (picking, cameras, 2D); they see the previous frame's render state.
- **Physics**: physics_RT BBs read/write IVP state; the step itself runs after the scripts (1.1).
- **Other objects' state**: entity transforms, attributes, data arrays, groups - any BB may read or write them.
- **Exceptions**: an SEH fault in a BB becomes `CKBR_OK` (MSVC builds, 2.7).
- Profiling does not change scheduling in Ballanced (engine change #26, `docs/engine-changes.md:1007-1053`).

---

## 8. Where Ballanced is known or likely to differ from retail

Source comments are sparse: the only CK2 markers are `CKBehavior.cpp:1276` ("CK2.dll: ...", compatible class id),
`:1445` (owner rollback), and the BallanceMMO engine-change comments at `:1143-1182`. Findings:

1. `CKBR_OK` semantics: SDK comment (`CKEnums.h:390`) vs `CKBehavior.cpp:2692`; retail not determined. A BB that
   returns `CKBR_OK` and leaves an input active would re-run next frame under the comment's rule, not in Ballanced.
   The bit-exact Level 1 replay is weak evidence that the common path matches.
2. CREATE, DELETE, RESETINBREAKPOINT are never sent (no send site); 57 / 44 BBs handle CREATE / DELETE. Retail not
   determined.
3. Message -> mask table (`CKBehavior.cpp:275-295`): RESET -> 0x1000 (= READSTATE); retail mapping not determined
   (the SDK's own `CKCB_BEHAVIORPPR` = 0x130 hints the original may have used another bit for RESET).
4. Robustness additions with no effect on acyclic graphs: `GetRealSource` cycle detection (`CKParameterIn.h:123-160`),
   `ShareSourceWith` cycle rejection (`CKParameterIn.cpp:41-58`), `AddDestination` cycle check
   (`CKParameterOut.cpp:58-104`).
5. SEH wrapper in `ExecuteFunction` (`:2658-2681`), and non-MSVC builds have none; retail not determined.
6. BallanceMMO engine changes in CK2: #21 local object accessors on 64-bit (`CKBehavior.cpp:1137-1184`, no effect on
   x86), #26 profiler clock reads (no scheduling effect). VxMath #2: `XArray::Sort` is `XDeterministicQSort`, verified
   against the modern MSVC `qsort` (`docs/engine-changes.md:70-103`); the retail CK2.dll imports `qsort`
   from the system `MSVCRT.dll`, and on Windows 11 that `qsort` gave the same permutations as `XDeterministicQSort`
   on random arrays with ties (checked 2026-12-19, `graph-bytecode.md` section 9; older Windows not checked).
7. Activation pass re-reads the script count per iteration (`CKBehaviorManager.cpp:26-27`) while `ExecuteBehaviors`
   snapshots it (`CKBeObject.cpp:25`); which one retail does: not determined.
8. `Activate` resets when `m_Flags == CKBEHAVIOR_NONE` (`CKBehavior.cpp:1205`) - odd condition, retail not determined.
9. In-memory `CKBehavior::Save` (used for scene initial values) writes sub-behaviours and graph locals only; a BB's own
   locals are not written (`:1693-1701`). Retail not determined.
10. Group delivery recursion tests `GetClassID() == CKCID_GROUP` exactly (`CKMessageManager.cpp:526`).
11. Manager order within a priority and all hash-iteration orders depend on Ballanced's hash table implementation.
12. Everything in sections 1-5 is a reconstruction; the only evidence of equivalence is the replay/trace comparisons
    recorded in the memory notes and `docs/engine-changes.md`, which cover the levels and events they exercised.

---

## What a bit-exact compiler must reproduce (summary)

1. Frame: managers' PreProcess -> scene switch -> `ManageObjectsActivity` -> activation pass (next-frame flags, scripts of
   listed objects only) -> objects in live `m_BeObjects` order -> scripts in priority order (stable) -> PostProcess
   (messages, deferred deletes, physics; order among them not determined).
2. Graph: frame-start link scan in `m_SubBehaviorLinks` order (deactivate all sources, then activate targets); initial
   stack = active subs in `m_SubBehaviors` order; pop top; after each block, its active outputs in output order, each
   output's links in IO link order; delay-0 targets pushed above the first pending entry of priority <= theirs (LIFO);
   blocks may run many times per frame; limit `maxIterations + 1` pops per graph Execute.
3. Delayed links: countdown on the link, decremented once per graph Execute, fire = target IO + owner ACTIVE,
   retrigger while in flight swallowed.
4. BB return: only bit 0; a BB's inputs are never auto-cleared (a graph's linked inputs are); a BB without a function
   stays active; a popped block runs even if deactivated meanwhile.
5. Parameters: pull evaluation of op chains on every read with update, exact read count and order, each evaluation
   also writing the op output's destinations; `SetValue` propagates to destinations, write pointers do not.
5b. Synchronous side paths: "Call Script" executes a script inside a block; physics listeners activate outputs and
   write output parameters during the physics step (visible next frame).
6. Messages: queued, delivered at PostProcess, acted on next frame; `WAITSFORMESSAGE` keeps graphs alive.
7. Callbacks are synchronous side effects of activation, scene changes, reset, pause/play, load; gated by masks.
8. External inputs: DeltaTime and time manager, CRT `rand`, input, render, physics, hash/id orders.
