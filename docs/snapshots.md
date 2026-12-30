# In-memory snapshots

Include `<reck2/CKSnapshotManager.h>` from the optional [HostAPI](host-runtime.md).
`CKGetSnapshotManager(context)` returns a borrowed version 1 manager or null.
Use the context thread between frames. Keep the host's input position and other
host data separately, keyed by the returned number.

```cpp
auto* m = CKGetSnapshotManager(context);
if (!m) return;
CKSnapshotResult result;
CKSNAPSHOT saved = m->Save(&result);
if (!saved) return;  // Inspect result and m->GetLastErrorText().

// After advancing this same world
result = m->Load(saved);
if (result == CKSNAPSHOT_LOST) return;  // Discard this world.
m->Free(saved);
```

`Check(saved)` performs the read-only preflight. Load repeats it. **BUSY** means
CK is executing, loading or waiting to finish deletions. **REFUSED** leaves
the world unchanged. **LOST** means a write or verification failed. Stop using
the world and rebuild it. Only **OK** permits resuming at the saved point.
Pass `CKSNAPSHOT_VERIFY` to Load to capture again and compare. Ordinary loads
skip this step. `Compare(a, b)` returns true on equality and reports the first
difference through `GetLastErrorText()`. Copy the text before another call.

Numbers belong to one live world. Clearing the context, replacing the level,
editing script structure or changing the support set invalidates them.
The manager checks the level lifetime and script versions on access.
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
* The behavior runtime's declared needs select the random sequence, camera
  settings, logical wave state and picture data. Picture data includes 2D
  geometry, materials, lights, texture settings, fog and mesh values.
  Without a declaration the manager keeps all four.
* Keep authored resources, application data and script declarations stable.
  This includes names, parameter enable settings and editor flags.
  A changed scene membership, initial condition, column layout, attribute
  binding, dependency option, mesh layout or callback binding can prevent
  loading. Drawing caches and device resources are outside the snapshot.
* Plain CK objects and simple parameter cells owned by a data array can be
  removed or recreated in vacant slots. Recreated objects get new native
  lifetimes. Old handles stay stale. An occupied ID with a different lifetime
  or an unsupported birth or deletion causes a refusal.

## Declaring manager state

Register once with `AddSupport(owner, support)`. Pass null for a manager with
no state. An active external manager that makes neither declaration blocks
Save. After retirement, declare the manager again before use. Keep the support
object alive with its owner. Its `Owns` method may claim
specific opaque parameters. It must then preserve their contents and rebuild
their references, including transitions to or from null.

Save writes deterministic bytes into a private section of at most
`UINT32_MAX` bytes. Check and Load must each read the entire section. Return
null on success or a borrowed error string on failure. Save and Check must
leave the world unchanged. Load runs after the CK records are back. After
all managers load, `Loaded()` can discard derived caches. CK cannot discover
DLL globals or function-local static state. The owning manager must account
for any such state that affects replay.
