# A full snapshot: CKRuntimeSnapshot that also makes the objects

CK2's `CKRuntimeSnapshot` lays a state over a project that is already loaded. A full snapshot starts from an empty
context. This is how the one becomes the other without a second mechanism, and which accessors CK2 needs for it. Built so
far: step 1, and the two sections named under step 4.

## The parts, in the order they are restored

| | part | who owns it | state |
|---|---|---|---|
| 1 | object table: number, class, name, owner, dynamic | CK2 (`CaptureObjects` / `CreateObjects`) | first cut |
| 2 | structure of the scripts (graphs, pins, links, types) | whoever owns the script classes | reCK2 has it (`program/codec.hpp`), not joined |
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
| 5 | CKRuntimeSnapshot | (internal) the script half of `CKSnapshotCodec` in a source file of its own | the container on other script classes | *own test*: `CKRuntimeSnapshot.cpp` does not compile on reCK2's classes (the new file does) |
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

## Open points

- Play. `Restore` refuses a playing context; `CKContext::Play` on a context that was reset resets the level, and that
  destroys the dynamic objects. `Restore` leaves the context "not reset", so `Play` after it resumes only: that is the order
  proposed here. Measured is only the other one: the experiment started play right after the level existed and restored into
  the playing engine, which `Restore` does not allow. So the first run of the whole chain has to prove this order.
- The managers' `OnCKPlay` runs after the restore then, and may write over what a section put back. Each section's
  owner has to look at its own.
- Part 4 names classes by number and objects by place, the table names classes by number. Classes registered by a plugin
  need its name; whether the game has any was not looked at.
- A value holding a time or an address of the process stays refused, as today.
