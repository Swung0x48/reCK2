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

A support that knows when its state changes can say so with `GetStateVersion()` (since 1.4): another number whenever
`Save` may write other bytes than it did. While the number stays, the service saves the same section again without a call,
and a Load of a snapshot with that section asks neither for `Check` nor for `Load`. Zero means that nobody knows, and is the default.

Physics saves the memory of its world as it is, 300 to 650 KB in the game's
levels, and a Load puts it back at the same addresses. Nothing of the solver is
taken down or built again (`physics-snapshots.md` of physics_RT).

## What the service keeps between two saves

Script layouts, class lists, object recipes, the order of scene members and the
bytes of each part serve again while they are right. Who the objects are (class
lists, free and dynamic IDs, recipes) goes by two counters: that of the script
engine's edits, and one that CK raises at a birth or death, a new name and the like
(`CKObjectsChanged`, `sdk/patches/0129`), which says what object it is about. An object's flag word has one writer,
`CKObject::ModifyObjectFlags`, which marks the object's ID (`sdk/patches/0130`); `m_ObjectFlags`, which a host may write
as a number, goes through it (`sdk/patches/0136`). Only marked words are read and written back. Contexts without a snapshot do none of this.

What a snapshot is refused for (attributes, attached scripts, message types, columns of arrays, scene graph nodes, sizes of
meshes) is looked at again only when whoever writes it says that it changed (`sdk/patches/0131`). Dependency options are
looked at every time. The members of scenes and groups, the initial values of a scene and the 2D entities are taken and put
back in the same way: whole, when one of their writers said something. `Part::key` in `src/snapshot/world.hpp` is the counter of each.

The scripts' state lies in memory of its own (`include/reck2/state/memory.hpp`), in chunks that stay where they are. A
save copies the small blocks of 256 bytes that were written since the last save or load, and takes over the others from
that one. A load of the same snapshot writes back only those. What an array's cell was made of goes back with the rest, who
has which place included.

Three kinds of CK's own state lie in a memory of the same sort, the world's (`CKWorldMemory`, `sdk/patches/0132`): the flag word a
scene has for each member, the rows, cells and texts of the data arrays, and for each `CKBeObject` its priority and whether it
waits for messages. What there is one of for each object is found by its `CK_ID` (`include/reck2/state/by_id.hpp`), and the object keeps
the address. A load that makes an object again, or puts one into a scene, asks for the address anew once the memory is back
(`find_places`). Rows come from `include/reck2/state/list.hpp`. `GetRow` and `GetElement` of an array give something to
read. Write a cell with `SetElementValue` and the like.

Nobody gets a pointer to write with. State is handed out as `const`, and `write(at, value)` or `write(at, from, bytes)`
(`include/reck2/state/mark.hpp`) marks the place and stores. That is the rule for all code of reCK2, and for what it prints and
stitches: a write that goes around it does not compile. There is one exception. The code of a script writes its own ports, the
masks of its children and its countdowns as plain words, since all records of the script are marked when the code runs for the
first time after a save or load. That takes one comparison a run, and a save compares some 20 to 60 KB more with the last copy.

A building block does want an address. It gets a handle (`CKLent.h` of CKBuildingBlocks, `include/reck2/blocks/lend.hpp`):
`CKWrite<T>(parameter)` marks the value at that moment, `CKRead<T>(parameter)` gives a `const` one and marks nothing. A handle can be
dereferenced, but not copied, moved or made a pointer, so an address does not outlive the call. CK's raw calls
(`GetWriteDataPtr` and the like) are hidden from the block libraries. What is left to care is a pointer into the value,
`&handle->field`: it must not outlive the handle.

**Code outside the block libraries still has the raw calls and must not keep an address of script state across a frame.** It asks
again in each frame, or calls `SetValue`. The value is marked once, when CK hands the address out, for reading too. Nothing at run
time notices an address that is kept, and what is written through it after a save is lost to the next load. Load with
`CKSNAPSHOT_VERIFY` goes by no mark and finds such a write, and with `whole` so does every Save and Load:
`written without a mark: the state of the parameter 43136 differs from byte 0`.

A 3D entity that is written puts itself on a list of the render manager (`RCK3dEntity::Written`, `sdk/patches/0128`), so
a save reads and a load writes those on the list alone. The list of moved entities and the scene graph's root, which are small, are taken
every time. Meshes do the same (`RCKMesh::Written`, `sdk/patches/0133`). `GetPositionsPtr` and the other calls that give an address
into a mesh count as writes of it, and the address is good until the next save or load. A new function of the render engine that writes what a snapshot keeps of an entity has to call it; the
patch says how to find all of them. A miss shows as for the scripts: `written without a mark: A02_Halfpipe_01 #42717`.
