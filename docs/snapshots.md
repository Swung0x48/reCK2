# In-memory snapshots

The host owns one service per reCK2 context. Include
`<reck2/CKSnapshotManager.h>` and link the reCK2 engine's
`reck2_snapshots` library. The header needs only the CK SDK.
Pass the same needs string used for script execution. Null requests all
outputs. Creation leaves CK's manager table and initialization order alone.

Create the service on the context thread, connect the managers in that world
and use it between frames. The host can declare its own state too, or keep it
separately, keyed by snapshot number. Destroy the service before closing its context.

```cpp
auto* m = CKCreateSnapshotManager(context, needs);
if (!m) return;
// Declare external managers here, including the stateless script runtime.
m->AddSupport(runtime, nullptr);
CKSnapshotResult result;
CKSNAPSHOT saved = m->Save(&result);
if (!saved) { CKDestroySnapshotManager(m); return; }

// After advancing this same world
result = m->Load(saved);
m->Free(saved);
CKDestroySnapshotManager(m);
if (result == CKSNAPSHOT_LOST) return;  // Discard this world.
```

`Check(saved)` performs the read-only preflight. Load repeats it. **BUSY** means
CK is executing, loading or waiting to finish deletions. **REFUSED** leaves
the world unchanged. **LOST** means a write or verification failed. Stop using
the world and rebuild it. Only **OK** permits resuming at the saved point.
Pass `CKSNAPSHOT_VERIFY` to Load to capture again and compare. Ordinary loads
skip this step. `Compare(a, b)` returns true on equality and reports the first
difference through `GetLastErrorText()`. Copy the text before another call.
An object made again under its old ID counts as a difference. Pass
`CKSNAPSHOT_ANY_LIFE` to compare two runs of the same frames, where scripts
make such objects anew. Everything else is still compared. A support whose
sections differ is asked whether they are the same state (`SameState`).

Numbers belong to one live world. Clearing the context, replacing the level,
editing script structure or changing the support set invalidates them.
A clear expires images on the next call, even without a level. Destruction
also releases them. A closed context rejects further world operations.
The service checks level lifetime and script versions on access.
`GetSize` reports logical bytes, excluding shared script layouts, class
lists, baseline geometry and container overhead. Zero means unavailable.
Free numbers as they leave the history.

## What a snapshot covers

`GetCapabilities(sink, user)` describes the scope. `FindUnsupported(sink, user)`
reports the current blockers, including undeclared managers and non-null
opaque parameters. Save reports the first blocker. Rows are borrowed during
the callback. Do not reenter CK.

* The manager keeps scripts, scheduling, plain parameter values, collections,
  curves, state chunks, time, messages, groups, data rows, scene flags,
  transforms, bounds, animation cursors, object flags and allocation order.
  Scripts read where 2D entities stand, so their geometry is always kept.
* The needs supplied at creation select the random sequence, camera
  settings, logical wave state and picture data. Camera settings include
  the current view and projection and how 3D sprites face the camera.
  Picture data includes materials, lights, texture settings,
  fog and mesh values. The material channels and groups of a mesh, which
  drawing changes, are put back through the mesh's own calls.
  Unknown needs keep all four.
* Keep authored resources, application data and script declarations stable.
  This includes names, parameter enable settings and editor flags.
  A changed column layout, attribute binding, dependency option or mesh
  layout can prevent loading. Scene membership, initial values and render
  callbacks with resolvable arguments are restored. Keep callback code
  loaded. Drawing caches and device resources are outside the snapshot.
* A plain CKObject, CKBeObject, CKGroup, CKMaterial or CK2dEntity without
  scripts, attributes or application data can be recreated. So can ordinary
  parameter cells owned by a table. Reuse requires a recipe for both lives.
  Recreated objects get fresh native lifetimes. Old handles stay stale.
  Other births and deaths cause a named refusal.
* CK saves the VxMath control word on the context thread. Hosts feed input
  frames, frame deltas, host clocks and their own random streams.

## A complete copy, for tests

With `whole` among the needs (`"replay+whole"`) each snapshot also keeps a
complete copy, and a Load with `CKSNAPSHOT_VERIFY` compares the world with it
as well. The ordinary comparison takes the records of a snapshot again, so it
cannot tell of a member that no record names. The copy goes the other way: it
has every byte of every object and of CK's managers but for the members that
`src/snapshot/whole.cpp` names with a reason. The error says which object
differs, at which byte of it, and the member if it is one the copy follows:
`3D Object Ball_Wood #42202 at byte 480`. A byte with no name is an offset in
the class. What the needs leave out is left out here too.

It takes some 20 MB and ten milliseconds a snapshot. It does not see what a
support keeps (its section is compared as always), pixels, device resources or
module globals.

## Declaring manager state

Register once with `AddSupport(owner, support)`. Pass null support for a
manager with no state. Pass null as the owner for one support of the host itself,
which claims no parameters and must outlive the service. An active external manager that makes neither declaration blocks
Save. After retirement, declare the manager again before use. Keep the support
object alive with its owner. Its `Owns` method may claim
specific opaque parameters. It must then preserve their contents and rebuild
their references, including transitions to or from null.

Save writes bytes into a private section of at most `UINT32_MAX` bytes. A Save
right after a Load must write the same ones: `CKSNAPSHOT_VERIFY` compares them.
If another way to the same state can give others, such as addresses, implement
`SameState` (since 1.3), which `Compare` asks about two sections that differ.
Check and Load must each read the entire section, or pass over it with `Skip`
(since 1.3). Write long data with a stable place in the section: a snapshot
shares each kilobyte that is as it was in the last one. Return
null on success or a borrowed error string on failure. Save and Check must
leave the world unchanged. Load runs after the CK records are back. After
all managers load, `Loaded()` can discard derived caches. CK cannot discover
DLL globals or function-local static state. The owning manager must account
for any such state that affects replay.

A support that saves the state of certain blocks can keep their list instead of
walking over all behaviors every time. `GetBehaviorVersion()` of the writer
(since 1.1) is another number after every edit of the context's behaviors: a
behavior, link or parameter created, deleted, loaded or edited, a prototype or
function set. It never repeats in a context, not even after a clear. Parameter
values and activation leave it alone, so ask those at every save.

Physics saves the memory of its world as it is, 300 to 650 KB in the game's
levels, and a Load puts it back at the same addresses. Nothing of the solver is
taken down or built again (`physics-snapshots.md` of physics_RT).

## What the service keeps between two saves

Script layouts, class lists, object recipes, the order of scene members and the
bytes of each part serve again while they are right. The first two go by the
counters of the script engine and by CK's lifetimes. Nothing announces a new
name, a scene flag or a moved entity, so the others are compared with the world
at every save. Contexts without a snapshot do none of this.

The scripts' records and values announce every write, by a mark on the memory written (`include/reck2/own/marks.hpp`).
So a save copies only what was written since the last save or load, and a load of the same snapshot writes only that
back. Running a script marks everything the script can write. A parameter's address is marked when CK hands it out,
for reading too, and is good until the next save: **code outside the blocks must not keep it and write through it
later.** `GetWriteDataPtr` again in each frame is enough. Load with `CKSNAPSHOT_VERIFY` goes by no mark and finds
such a write, and with `whole` so does every Save: `written without a mark: parameter 43136`.
