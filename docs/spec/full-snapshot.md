# A full snapshot: CKRuntimeSnapshot that also makes the objects

CK2's `CKRuntimeSnapshot` lays a state over a project that is already loaded. A full snapshot starts from an empty
context. This is how the one becomes the other without a second mechanism, and which accessors CK2 needs for it. Built so
far: steps 1 and 2, and the two sections named under step 4. `tests/container` runs them on CK2 with reCK2's script classes:
a set of running scripts goes into an empty context from the bytes alone and goes on there.

## The parts, in the order they are restored

| | part | who owns it | state |
|---|---|---|---|
| 1 | object table: number, class, name, owner, dynamic | CK2 (`CaptureObjects` / `CreateObjects`) | first cut |
| 2 | structure of the scripts (graphs, pins, links, types) | whoever owns the script classes | reCK2: `own/script_objects.hpp`, joined to 1 by `maker` |
| 3 | contents of the objects (state chunks, scene members, attributes, scripts of an object) | CK2 | next |
| 4 | running state: today's `Capture` / `Restore` with its sections | CK2; reCK2's script state; BallanceMMO's physics blob | works on made objects |

Part 4 compares the catalogue of the live world (class, name, order) with the snapshot's before it writes anything. So
parts 1 to 3 run before `Restore`, as calls of their own with bytes of their own. `Capture`, `Restore` and their format
("CKS2") stay as they are, and nobody who uses them today sees a change. A full snapshot is the bytes one after another.

## Step 1: the object table

    struct CKSnapshotObjectMaker {   // for an object the caller makes in its own way
        void *state;
        CKObject *(*make)(void *state, CK_ID number, CK_CLASSID cid,
                         const char *name, CKBOOL dynamic);   // null: CreateObject makes it
    };
    CKSnapshotResult CaptureObjects(CKContext *, CKDWORD revision, XArray<CKBYTE> &output);
    CKSnapshotResult CreateObjects(CKContext *, CKDWORD revision, const CKBYTE *data, int size,
                                   const CKSnapshotObjectMaker *maker = nullptr);

- Words are 32 bits, little endian: magic "CKO1", revision, kind, base name (length, bytes), base check, highest number,
  number of objects; per object number, class, flags, owner's number, name (length + 1, bytes; 0 = no name); then the
  numbers of the dynamic objects and the free numbers, both in the manager's order; CRC.
- Objects stand in catalogue order (by class, within a class in the manager's list order). Lists that go by class
  therefore come back in the same order; making them in number order alone would not give that.
- `kind` is 0 = full. Kind 1 = difference is reserved: base name and base check say which full snapshot it goes on. Today
  both are empty and anything else is refused. They are named once, here at the front of the whole snapshot; the sections
  of part 4 carry nothing of it.
- Making: the numbers still missing are put on the manager's free list so that `RegisterObject` hands them out in the
  order wanted, then every object is made with no name (a class may take "use the current one" for a name that exists),
  named, and given its owner. No placeholder objects: a number nobody has simply is not handed out.
- A level makes its scene in its constructor. The scene has a flag for that and is wanted right after its level.
- An object that is there already (the render manager's default material) is accepted if its number and class are the
  table's. Any other object, or one that got another number, is a refusal. After a refusal once making has begun the
  context is thrown away, as with `Restore`.
- `maker` is for reCK2: its script objects are bound to entries of the module, so the structure (part 2) is decoded first
  and `make` adopts the entry before the constructor runs. It is also how a host answers the default material (known by
  class and name) with the render manager's own.

Not covered yet: a structure parameter's members and the parameters in array cells are in the table like any object, but
the values that name them come with part 3 (rows 8 and 9 below). Tried on small worlds and on 45,000 objects made up for it,
not on the game's own objects.

## Step 2: the scripts' structure

`ScriptObjects` (`own/script_objects.hpp`) writes the program in its binary form (`codec/binary.hpp`), which has the CK_IDs
of the table, and in front of it the names of the functions that blocks were given beside their prototypes'. The host has
the names (`FunctionNames`); a function without one is a refusal, never an address. `read` checks everything before it
changes anything: the blocks and the parameter types the program names have to be registered. Then it puts the program
into the engine, and `maker` makes each script object for its entry, with the functions of its block or operation bound.
No callback of a block runs. The runner may be there already; it finds all scripts new.

The values are empty after that, or zero where the type fixes the size. Two kinds of them are not in the script section and have to be made before `Restore`:
addresses (a block's load callback makes them) and objects of the world.

On reCK2's classes a snapshot begins with the word "CKR2" and not "CKS2", because the walk over the objects has nothing of
the scripts; the script section has it all, and `Capture` and `Restore` refuse without that section.

## What the later steps need from CK2, in the order to propose it

"Matters" is what the restore experiment on 37 recordings showed when the item was left out (its report calls the items
kinds 1 to 16): **yes** = the run fails or the restore refuses; no = the outputs were equal without it; untried = never left
out. Where the experiment does not speak the reason stands instead, marked *own test* or *inferred*. "Here" = on the branch `reck2/snapshot` of CK2.

| | class | accessor | for | matters |
|---|---|---|---|---|
| 1 | CKObjectManager | `CKERROR SetFreeObjectIDs(int count, const XObjectArray &ids)`: the highest number and the free ones; refuses one in use | the numbers | *inferred*: values hold numbers; the experiment made all 43,717 in place, none in another - here |
| 2 | CKObjectManager | `CKERROR SetClassObjectOrder(CK_CLASSID cid, const XObjectArray &ids)`: same members, this order | the catalogue | *own test*: `Restore` compares the order and refuses - here |
| 3 | CKObjectManager | `CKERROR SetDynamicObjectOrder(const XObjectArray &ids)` | the order dynamic objects die in | untried - here |
| 4 | CKRuntimeSnapshot | `CaptureObjects`, `CreateObjects` | step 1 | *own test*: `Restore` refuses an empty context - here |
| 5 | CKRuntimeSnapshot | (internal) the script half of `CKSnapshotCodec` in a source file of its own | the container on other script classes | *own test*: `CKRuntimeSnapshot.cpp` did not compile on reCK2's classes - here (`CKSnapshotCodec.h`, `CKSnapshotScripts.cpp`; reCK2's is `src/classes/snapshot_scripts.cpp`) |
| 6 | CKBeObject | `CKERROR SetScripts(const XObjectPointerArray &scripts)`: the list and its order, no owner change, no ATTACH | scripts of an object | *inferred*: `AddScript` changes the owner and calls the blocks; the experiment wrote the private list and never left it out |
| 7 | CKScene | `CKERROR SetObjectDescs(const XArray<CKSceneObjectDesc> &descs)`: members, flags and initial values in walking order | the scene | **yes** for members (670 of 714 are not in its Save), no for the order (kind 13) |
| 8 | CKParameter | `CKERROR SetTypeWithoutCreate(CKGUID type)`: type and size, not the type's create function | a structure's members are objects of the table already | *inferred*: create makes new objects (CKCallbackFunctions.cpp, `CKStructCreator`) |
| 9 | CKDataArray | `CKERROR SetElementParameter(int row, int column, CKParameterOut *parameter)` | parameters in cells (`Load` without a file makes new ones) | untried (kind 5) |
| 10 | CKAttributeManager, CKMessageManager | none: register again by name in the captured order with the public calls, refuse if a number differs | numbers kept in values | untried (kind 4) |
| 11 | CKAttributeManager | `CKERROR SetAttributeObjectOrder(CKAttributeType type, const XObjectPointerArray &objects, CKBOOL global)` | lists by attribute | untried |
| 12 | CKObjectManager | `AddSingleObjectActivity` is there; a way to walk the table is missing: `int GetSingleObjectActivities(XArray<CK_ID> &pairs)` | active in one scene only | no (kind 10) |
| 13 | CKBehaviorManager | `int GetNextFrameTableSize()`, `void SetNextFrameTableSize(int buckets)` | walking order of a hash table | no (kind 14); the script section finds the size with public calls |
| 14 | CKContext | `void SetPreviousScene(CKScene *scene)` | behaviour context | no (kind 15) |

Not in CK2, so not in this list: the curve's length and tangents (kind 6) and the 2D, light and mesh members belong to the
render engine; fonts, database and particle managers (7, 8, 11) and the physics' attribute number (9) to their plugins,
each a section of its own; screen modes (16) to the host. Kind 3 (address values: a block's load callback makes them again)
needs no accessor, only a pass over the blocks after part 3, before part 4 checks that the values are there. Kind 12
(owners of parameters outside scripts) is in the table.

## The order

Shown by `tests/container` ("In a level"), on a level with scripts and with objects that came while it ran:

1. **the managers' start**: in the empty context a level that is made for it, `Play`, `Pause`, and the level goes again
2. `ScriptObjects::read`, then `CreateObjects` with its maker
3. the contents of the objects (step 3)
4. `Restore`
5. `Play`

- `Restore` before the contents is refused: it compares the scripts of an object and the members of a scene.
- `Play` after `Restore` only resumes, because `Restore` leaves the context "not reset". A block is told so
  (CKM_BEHAVIORRESUME) and nothing else, the bytes are the same before and after it, and the scripts go on.
- For 3 the test uses `AddScript` and `AddObjectToScene`. They call blocks and change script state; 4 puts that right in the
  test, but a block of the game may do more when it is told (row 6).
- `Play` between 2 and 4 resets the level, since the context was never played. That destroys the dynamic objects, and
  `Restore` refuses then. While it plays, `Restore` refuses in any case.
- Why 1: some managers make what they need in an `OnCKPlay` that sees a reset context, and the resuming `Play` of 5 is none.
  The physics does so (`CKIpionManager::OnCKPlay` calls `CreateEnvironment`), and its section needs the environment in 4.
  So does the LOD manager. In the test a manager of this kind has nothing without 1.

The experiment played right after its level existed, which had the effect of 1. Only the game can show the rest:

- which way the physics gets its environment. Try first that its section's owner calls `CreateEnvironment` itself, which is
  public and does nothing when there is one, between 3 and 4: it looks for the attribute "Coll Detection ID" on the objects
  of the world, so in 1 it finds none and the manager reads no collision identifier from then on. After 1 it would have to
  look again (`SetupCollisionDetectID`). Without the physics only the LOD manager needs 1;
- what the resuming `Play` does after `Restore`. Read, not run: the input manager clears the keyboard and its queue, the
  time manager takes the clock from now, the collision manager computes its boundaries again; and every block with an owner
  gets CKM_BEHAVIORRESUME, on which Text Display shows its sprite, Simple Shadow and TT Sky add their render callbacks, and
  the particle systems take the mesh off their emitter. TT Sky and the particle systems read an address from a local
  parameter there. Capture before and after 5 and compare.

## Open points

- Part 4 names classes by number and objects by place, the table names classes by number. Classes registered by a plugin
  need its name; whether the game has any was not looked at.
- A value holding a time or an address of the process stays refused, as today.
