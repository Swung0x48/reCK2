#pragma once

// The program part of the graph bytecode (docs/spec/graph-bytecode.md sections
// 2-4): every entry with its program fields and ordered lists. State (active
// bits, link countdowns, parameter values) is not here; it belongs to the state
// store.
//
// This file gives read access and the lowest-level constructors. The
// constructors only create an entry and append it to its owner's list: no
// re-sorting, no side effects on other fields, no structure version. Those
// rules belong to the edit operations (edit.hpp), which are built on top of
// this layer.
//
// Every entry but a prototype import is a CKObject in CK. Such an entry starts
// with object_flags::Visible set, as CKObject::CKObject sets it, and carries
// the CK_ID the world gave it (object_id, 0 until given): the module does not
// allocate CK_IDs.
//
// Addresses (n1-handles.md H2): an entry stays where it is from its creation
// until it is freed. Creating other entries does not move it, so the
// characters of its name stay where they are until the name itself is set
// again, as CK's m_Name only changes in SetName. A block may keep such a
// pointer across calls (Calculator keeps pointers into its parameters).

#include <array>
#include <cstdint>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "reck2/program/classes.hpp"
#include "reck2/program/flags.hpp"
#include "reck2/program/ids.hpp"
#include "reck2/program/stable.hpp"

namespace reck2::program {

// CKCID_BEOBJECT (CKDefines.h), the compatible class a new CKBehavior gets.
inline constexpr std::uint32_t ClassIdBeObject = 19;

// CKObject::m_Name. CK tells a NULL name from an empty one (CKStrdup keeps
// NULL, CKGlobals.cpp), and readers see the difference: the object parameter's
// string function and the unique-name numbering skip a NULL name but not an
// empty one (CKCallbackFunctions.cpp CKObjectStringFunc, CKContext.cpp
// CKContext::GetObjectSecureName). Links and the parameters
// CKParameterOperation::Reconstruct creates start with a NULL name. So a name
// is nullable here: std::nullopt is NULL.
using Name = std::optional<std::string>;
using NameView = std::optional<std::string_view>;

inline Name to_name(NameView name) {
    return name ? Name(std::string(*name)) : Name();
}

enum class BehaviorKind : std::uint8_t { Graph, Function };

// A parameter that holds a value: an output parameter (has destinations) or a
// local parameter (has none). CKParameterOut and CKParameterLocal share every
// other program field.
enum class ParamClass : std::uint8_t { Out, Local };

// A function block's function or callback. CK stores a raw pointer
// (BehaviorBlockData::m_Function, m_Callback); here it is named by the
// prototype import whose function (or callback) it is, or by a number the host
// registered with the interpreter for a function no prototype gives (for
// example a function swapped in with SetFunction). Both empty: no function.
// The interpreter resolves it (S7).
struct Kernel {
    PrototypeId prototype;
    std::uint32_t host = 0;

    bool operator==(const Kernel&) const = default;
};

// CKBehavior.
struct Behavior {
    // What the scheduler reads at every Execute comes first, side by side.
    BehaviorKind kind = BehaviorKind::Graph;
    std::uint32_t flags = 0;  // program bits of m_Flags (behavior_flags::ProgramMask)
    std::int32_t priority = 0;
    Kernel function;  // function block only: m_Function, see below
    std::vector<IoId> outputs;
    std::vector<LinkId> links;         // graph only (BehaviorGraphData), as are
    std::vector<BehaviorId> children;  // children and operations

    Name name;
    std::uint32_t object_id = 0;
    std::uint32_t object_flags = 0;  // program bits of CKObject::m_ObjectFlags
    std::uint32_t compatible_class = ClassIdBeObject;
    std::uint32_t owner_object = 0;  // CK_ID of the owning CKBeObject, 0 = none; a world object
    BehaviorId parent;               // enclosing graph, none for a root
    ParamInId target;                // m_InputTargetParam: an input parameter outside input_params

    std::vector<IoId> inputs;
    std::vector<ParamInId> input_params;
    std::vector<ParamId> output_params;
    std::vector<ParamId> local_params;
    std::vector<OperationId> operations;

    // Function block only (BehaviorBlockData).
    // - prototype: the GUID and version the block reports (m_Guid, m_Version),
    //   empty for GUID 0 and version 0. SetPrototypeGuid and SetVersion change
    //   it without rebinding anything.
    // - binding: the import InitFctPtrFromPrototype last bound the block from.
    //   It gives the callback mask (m_CallbackMask has no other writer) and the
    //   callback argument.
    // - function, callback: m_Function and m_Callback; binding sets them, and
    //   SetFunction / SetCallbackFunction replace them one by one.
    PrototypeId prototype;
    PrototypeId binding;
    Kernel callback;

    // Structure version (graph-bytecode.md section 3). Meaningful on a root;
    // it only grows, also across the times the behavior is not a root.
    std::uint32_t structure_version = 0;

    bool operator==(const Behavior&) const = default;
};

// CKBehaviorIO. The direction is in object_flags (object_flags::IoIn / IoOut).
struct Io {
    Name name;
    std::uint32_t object_id = 0;
    std::uint32_t object_flags = 0;
    BehaviorId owner;
    // CKBehaviorIO::m_Links: the links that start at this IO, in CK's order.
    // Same-frame propagation walks this list, and its order does not follow from
    // the graph's link list (CKBehaviorLink::SetInBehaviorIO appends).
    std::vector<LinkId> links;

    bool is_input() const;
    bool is_output() const;

    bool operator==(const Io&) const = default;
};

// CKBehaviorLink. CK names the ends m_InIO (start) and m_OutIO (end).
struct Link {
    IoId start;
    IoId end;
    std::int16_t initial_delay = 1;  // short in CK; the CKBehaviorLink constructor sets 1
    std::uint32_t object_flags = 0;
    std::uint32_t object_id = 0;
    Name name;

    bool operator==(const Link&) const = default;
};

// CKParameterIn. It has no value; reads go to its source.
struct ParamIn {
    Name name;
    std::uint32_t object_id = 0;
    std::uint32_t object_flags = 0;
    Guid type;
    Ref owner;  // a behavior or an operation
    // Like CK's union m_OutSource / m_InShared: a parameter (output or local)
    // when object_flags::ParamInShared is clear, another input parameter when it
    // is set; none when empty.
    Ref source;

    bool is_shared() const { return (object_flags & object_flags::ParamInShared) != 0; }

    bool operator==(const ParamIn&) const = default;
};

// CKParameterOut or CKParameterLocal.
struct Param {
    Name name;
    std::uint32_t object_id = 0;
    std::uint32_t object_flags = 0;
    ParamClass cls = ParamClass::Out;
    Guid type;
    Ref owner;  // a behavior or an operation
    // CKParameterOut::m_Destinations, in propagation order. Always empty for a
    // local parameter. A destination is an output or local parameter, never an
    // input parameter (AddDestination takes a CKParameter).
    std::vector<ParamId> destinations;

    bool operator==(const Param&) const = default;
};

// CKParameterOperation. Its function is not a program field: CK looks it up
// from the operation GUID and the three parameter types (Update).
struct Operation {
    Name name;
    std::uint32_t object_id = 0;
    std::uint32_t object_flags = 0;
    Guid operation;
    ParamInId in1;
    ParamInId in2;
    ParamId out;
    BehaviorId owner;

    bool operator==(const Operation&) const = default;
};

// Prototype import: one per (GUID, version).
struct Prototype {
    Guid guid;
    std::uint32_t version = 0;

    bool operator==(const Prototype&) const = default;
};

// What the program needs to know about a world object (a CKBeObject) that owns
// behaviors: its class, for the compatible-class checks, and the parameter
// type a "myself" local parameter takes for it (CKParameterLocal::
// SetAsMyselfParameter: CKParameterManager::ClassIDToType of the class, or
// CKPGUID_BEOBJECT when that gives no type). The world declares its objects;
// an owner CK_ID that is not declared counts as no object, as
// CKContext::GetObject gives NULL for it.
struct WorldObject {
    std::uint32_t class_id = 0;
    Guid this_type;

    bool operator==(const WorldObject&) const = default;
};

// Whoever keeps something derived from the program hears here, at once, what no longer holds.
class Watcher {
public:
    // The program under a root was edited, or is just being edited: what it is now is only there once the edit is over.
    virtual void edited(BehaviorId root) = 0;
    // An entry was freed: its handle finds nothing any more.
    virtual void freed(Ref entry) = 0;
    // This behavior or parameter itself, its lists or its wires, was or is just being edited, in a script or not.
    virtual void changed(Ref /*entry*/) {}

protected:
    ~Watcher() = default;
};

class Module {
public:
    // Moved, never copied: the slots hold the addresses of the entries, which
    // a move keeps.
    Module() = default;
    Module(Module&&) = default;
    Module& operator=(Module&&) = default;

    // Read access. A handle that is empty, out of range, stale or of another
    // kind gives nullptr. Handles are only meaningful in the module that issued
    // them: nothing tells a handle from another module apart.
    const Behavior* behavior(BehaviorId id) const { return find<Behavior>(id, Kind::Behavior); }
    const Io* io(IoId id) const { return find<Io>(id, Kind::Io); }
    const Link* link(LinkId id) const { return find<Link>(id, Kind::Link); }
    const ParamIn* param_in(ParamInId id) const { return find<ParamIn>(id, Kind::ParamIn); }
    const Param* param(ParamId id) const { return find<Param>(id, Kind::Param); }
    const Operation* operation(OperationId id) const { return find<Operation>(id, Kind::Operation); }
    const Prototype* prototype(PrototypeId id) const { return find<Prototype>(id, Kind::Prototype); }

    // Kind of the entry a handle names; nullopt when the handle is not valid.
    std::optional<Kind> kind(Ref ref) const;

    // Typed handle for an untyped one (for owners and sources); empty when the
    // handle is not valid or names another kind.
    BehaviorId as_behavior(Ref ref) const;
    IoId as_io(Ref ref) const;
    LinkId as_link(Ref ref) const;
    ParamInId as_param_in(Ref ref) const;
    ParamId as_param(Ref ref) const;
    OperationId as_operation(Ref ref) const;

    // Number of entry numbers handed out, and the live handle for a number
    // (empty when out of range or freed). Together they walk every entry, e.g.
    // to find the roots: behaviors without a parent.
    std::uint32_t entry_count() const;
    Ref entry(std::uint32_t index) const;

    // Walk live roots in entry order without looking up every parameter.
    template<class Visit>
    void each_root(Visit visit) const {
        for (std::uint32_t i = 0; i < slots_.size(); ++i) {
            const auto& slot = slots_[i];
            if (slot.kind != Kind::Behavior || !slot.entry) continue;
            const auto& b = *static_cast<const Behavior*>(slot.entry);
            if (!b.parent) visit(BehaviorId{i, slot.generation}, b);
        }
    }

    // The root above a behavior: the last one up the parent chain (the
    // behavior itself when it has no parent). Empty for an invalid handle.
    BehaviorId root_of(BehaviorId id) const;

    // The scripts of a world object (CKBeObject::m_ScriptArray), in order;
    // nullptr when it has none. The list belongs to the program because its
    // order is execution order; the object itself is the world's.
    const std::vector<BehaviorId>* scripts(std::uint32_t object) const;

    // A declared world object; nullptr for 0 or an undeclared CK_ID.
    const WorldObject* object(std::uint32_t id) const;

    // CK class hierarchy used by the edit operations (classes.hpp).
    const ClassHierarchy& classes() const { return classes_; }
    ClassHierarchy& classes() { return classes_; }

    // Lowest-level mutable access, for edit operations and importers. Nothing
    // keeps the entries consistent with each other here. The pointer is valid
    // until the entry is freed.
    Behavior* behavior_mut(BehaviorId id);
    Io* io_mut(IoId id);
    Link* link_mut(LinkId id);
    ParamIn* param_in_mut(ParamInId id);
    Param* param_mut(ParamId id);
    Operation* operation_mut(OperationId id);

    // Declares or redeclares a world object. forget_object also drops its
    // script list; behaviors that name it as owner keep the CK_ID, as CK
    // keeps m_Owner.
    void declare_object(std::uint32_t id, const WorldObject& object);
    void forget_object(std::uint32_t id);

    // The script list of `object`, created empty when missing.
    std::vector<BehaviorId>& scripts_mut(std::uint32_t object);
    // Forgets the script list of `object` (CKBeObject deletes its array when
    // it becomes empty or the object goes away).
    void drop_scripts(std::uint32_t object);

    // Frees an entry: its number can be reused, with the generation raised so
    // old handles stay invalid. References to it elsewhere are left as they
    // are; they become stale handles. Prototype imports are never freed.
    bool free_entry(Ref ref);

    // Structure versions. touch() records that an edit changed the program
    // under the root of `id` (looked up now). Outside a batch the root's
    // version goes up at once; inside one, every root touched goes up once
    // when the outermost batch ends. Batches nest.
    void touch(BehaviorId id);
    void begin_batch();
    void end_batch();

    // What has been edited, for whoever keeps something made from the program: the number of version increases of all
    // roots so far, and the behaviors that had one as a root since the last call, each once, in the order of the
    // first (those freed since are left out; one may be no root any more).
    std::uint64_t edits() const { return edits_; }
    void watch(Watcher& watcher) { watchers_.push_back(&watcher); }
    void unwatch(Watcher& watcher) { std::erase(watchers_, &watcher); }
    // Tells them. touch() does it for a behavior, touch_entry (edit.hpp) for a parameter.
    void tell_changed(Ref entry);
    std::vector<BehaviorId> take_edited();
    std::vector<BehaviorId> edited() const;                   // the same, and they stay
    bool any_edited() const { return !edited_.empty(); }  // since then

    // Constructors of floating entries, as CKContext::CreateObject makes them:
    // no owner, in no list. A new CKBehavior is a function block without a
    // prototype, flagged BUILDINGBLOCK | TOPMOST | USEFUNCTION
    // (CKBehavior::CKBehavior). A new operation has no parameters yet.
    BehaviorId new_behavior(NameView name);
    IoId new_io(NameView name);
    LinkId new_link();
    ParamInId new_param_in(Guid type, NameView name);
    ParamId new_param(ParamClass cls, Guid type, NameView name);
    OperationId new_operation(NameView name);

    // Constructors. Each creates one entry and appends it to the end of its
    // owner's list. An empty handle comes back when an argument is not valid;
    // an empty handle passed where CK accepts NULL is valid. A behavior made
    // without a parent is a root and keeps TOPMOST, as a fresh CKBehavior has
    // it; with a parent it is cleared, as AddSubBehavior does.

    // The import for (guid, version); the existing one if there is one.
    PrototypeId add_prototype(Guid guid, std::uint32_t version);

    // A graph, or a function block using prototype `proto`. With a parent graph
    // it is appended to the parent's children; without one it is a root.
    // A function block gets behavior_flags::BuildingBlock | UseFunction, as
    // CKBehavior::UseFunction sets them.
    BehaviorId add_graph(BehaviorId parent, NameView name);
    BehaviorId add_block(BehaviorId parent, PrototypeId proto, NameView name);

    IoId add_input(BehaviorId owner, NameView name);
    IoId add_output(BehaviorId owner, NameView name);

    ParamInId add_input_param(BehaviorId owner, Guid type, NameView name);
    ParamId add_output_param(BehaviorId owner, Guid type, NameView name);
    ParamId add_local_param(BehaviorId owner, Guid type, NameView name);
    // Creates the target parameter and sets it as the behavior's target.
    ParamInId add_target_param(BehaviorId owner, Guid type, NameView name);

    // A link in `graph`, appended to the graph's links and, when start is
    // given, to start's links. Either end may be empty, as in CK (a new
    // CKBehaviorLink has null ends).
    LinkId add_link(BehaviorId graph, IoId start, IoId end, std::int16_t initial_delay);

    // An operation in `graph` with its two inputs and its output, named and
    // flagged as CKParameterOperation::Update does ("Pin 0", "Pin 1", "Pout 0";
    // the output gets object_flags::ParamOutParamOp).
    OperationId add_operation(BehaviorId graph, Guid operation, Guid out_type, Guid in1_type,
                              Guid in2_type);

    // Source of an input parameter: a parameter, or sharing another input's
    // source. set_source_raw clears object_flags::ParamInShared and
    // share_source_raw sets it, also with an empty source: CK's
    // SetDirectSource(NULL) unplugs the input, ShareSourceWith(NULL) shares with
    // nothing. False on an invalid handle; an empty source is valid. None of
    // CK's refusals and no structure version: the edit operations
    // set_direct_source and share_source_with (edit.hpp) add those.
    bool set_source_raw(ParamInId in, ParamId source);
    bool share_source_raw(ParamInId in, ParamInId other);

    // Appends `dest` to an output parameter's destinations. False when `out`
    // is a local parameter or a handle is not valid. None of CK's refusals:
    // add_destination (edit.hpp) adds them.
    bool add_destination_raw(ParamId out, ParamId dest);

    // Numbering and the rest of the module, for the codec (codec/binary.hpp).
    //
    // generation(n): the generation number n has now, live or freed (0 when n
    // was never handed out). free_numbers(): the freed numbers in the order
    // the free list holds them; the next new entry takes the last one.
    // in_batch(): a batch is open (the codec refuses to encode then, because
    // the roots it has touched are not part of the program).
    std::uint32_t generation(std::uint32_t number) const;
    const std::vector<std::uint32_t>& free_numbers() const { return free_slots_; }
    const std::map<std::uint32_t, WorldObject>& objects() const { return objects_; }
    const std::map<std::uint32_t, std::vector<BehaviorId>>& all_scripts() const { return scripts_; }
    bool in_batch() const { return batch_depth_ > 0; }

    // Restoring a module number by number, for decoders. On a module that has
    // handed out no number yet, call one restore per number in increasing
    // order (each takes the next number), then set_free_order once. A restored
    // entry is stored as given: references in it are not checked, as a decoded
    // program may hold stale handles. restore_free leaves the number freed
    // with the given generation; set_free_order gives the free list, which
    // must hold each freed number once. A prototype import that repeats an
    // existing (GUID, version) is refused, as is a generation of 0.
    Ref restore(std::uint32_t generation, Behavior entry);
    Ref restore(std::uint32_t generation, Io entry);
    Ref restore(std::uint32_t generation, Link entry);
    Ref restore(std::uint32_t generation, ParamIn entry);
    Ref restore(std::uint32_t generation, Param entry);
    Ref restore(std::uint32_t generation, Operation entry);
    Ref restore(std::uint32_t generation, Prototype entry);
    bool restore_free(std::uint32_t generation);
    bool set_free_order(std::vector<std::uint32_t> order);

private:
    struct Slot {
        Kind kind;
        std::uint32_t generation;
        void* entry;  // in the StableVector of its kind; null when freed
    };

    template <typename T>
    const T* find(Ref ref, Kind kind) const {
        if (ref.index >= slots_.size())
            return nullptr;
        const Slot& slot = slots_[ref.index];
        return slot.generation == ref.generation && slot.kind == kind ? static_cast<const T*>(slot.entry) : nullptr;
    }
    Ref new_slot(Kind kind, void* entry);
    template <Kind K, typename T>
    Id<K> push(StableVector<T>& store, T value);
    template <Kind K, typename T>
    Ref restore_entry(StableVector<T>& store, std::uint32_t generation, T value);
    void bump(BehaviorId root);
    BehaviorId add_behavior(BehaviorId parent, BehaviorKind kind, NameView name);
    IoId add_io(BehaviorId owner, std::uint32_t direction, NameView name);
    ParamInId make_param_in(Ref owner, Guid type, NameView name);
    ParamId make_param(Ref owner, ParamClass cls, Guid type, NameView name);

    std::vector<Slot> slots_;
    // Entries by kind. A StableVector keeps every element where it is when
    // another is appended, which gives
    // the address rule above.
    StableVector<Behavior> behaviors_;
    StableVector<Io> ios_;
    StableVector<Link> links_;
    StableVector<ParamIn> param_ins_;
    StableVector<Param> params_;
    StableVector<Operation> operations_;
    StableVector<Prototype> prototypes_;
    std::vector<PrototypeId> prototype_ids_;  // entry handle of prototypes_[i]
    std::size_t last_prototype_ = 0;          // the one add_prototype found last

    std::vector<std::uint32_t> free_slots_;                 // freed numbers, reused last-in first-out
    std::array<std::vector<void*>, KindCount> free_storage_;  // per kind: the entries freed, for new ones

    std::map<std::uint32_t, WorldObject> objects_;              // by CK_ID
    std::map<std::uint32_t, std::vector<BehaviorId>> scripts_;  // by object CK_ID
    ClassHierarchy classes_;

    int batch_depth_ = 0;
    std::vector<BehaviorId> batch_roots_;  // roots touched in the open batch, in first-touch order
    std::uint64_t edits_ = 0;
    std::vector<Watcher*> watchers_;
    std::vector<std::uint32_t> edited_;  // entry numbers
    std::vector<bool> is_edited_;        // by entry number
};

}  // namespace reck2::program
