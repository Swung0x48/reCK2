#pragma once

// Script state (docs/spec/graph-bytecode.md sections 2 and 8): every state
// field of the entries of a program. A Store belongs to one VM; nothing here
// is global. What decides what runs and the values lie in own::Nodes, one copy
// the classes (sdk/ck) work on too; the rest, the interpreter's bookkeeping,
// is the store's.
//
// An entry has its state from its creation until it is freed, as a CK object
// carries its own fields (n1-handles.md H2). The edit operations of the
// program module do not know the store, so the owner of both calls sync()
// after every edit: an entry the edit created gets its initial state there,
// a freed one loses its state, and what the records keep of the program (see
// BehaviorRecord) follows the edit. The rules by which an edit
// changes the state of existing entries are in edits.hpp.
//
// The readers below see the state of every live entry, whether a registered
// root's walk reaches it or not (n1-handles.md H2b): a link
// RemoveSubBehaviorLink left in an IO's list, a behaviour RemoveSubBehavior
// took out of a children list while a link still leads to it, a parameter
// only referenced from outside a walk. The walks only decide what a graph
// state mirror lists and in which order (mirror.hpp). An entry reads as one
// without state only when the handle is empty, stale or of another kind, or
// the store was not synced since the edit that created it.
//
// Addresses: a parameter's value stays where it is until its size changes or
// the entry is freed; creating other entries, registering roots, sync and a
// restore of the same size do not move it. A block may keep the pointer
// across calls (Calculator keeps pointers into its parameters). The other
// state records stay where they are until their entry is freed: the records
// sit in a program::Pool. A value's bytes stay for another
// reason, the in-place write of the same size (they live in a buffer of
// their own, which a moved record would take along).
//
// Not stored: CKBehavior::m_LastExecutionTime (profiling only, depends on the
// clock). The graph's iterator stack is stored as the queued entries; its size
// is m_BehaviorIteratorIndex.

#include <cstdint>
#include <functional>
#include <memory>
#include <type_traits>
#include <utility>
#include <optional>
#include <span>
#include <vector>

#include "reck2/own/nodes.hpp"
#include "reck2/program/flags.hpp"
#include "reck2/program/ids.hpp"
#include "reck2/program/program.hpp"
#include "reck2/program/stable.hpp"
#include "reck2/state/world.hpp"

namespace reck2::state {

// CKBehavior state, but for its flags, which are in the node's record.
struct BehaviorState {
    // Graph only (BehaviorGraphData): the delayed-link list m_Links, and the
    // iterator stack m_BehaviorIterators up to m_BehaviorIteratorIndex (the
    // last entry is the top).
    std::vector<program::LinkId> delayed;
    std::vector<program::BehaviorId> stack;

    bool operator==(const BehaviorState&) const = default;
};

// CKBehaviorLink state. The countdown starts at 1, as the CKBehaviorLink
// constructor leaves it (CKBehaviorLink.cpp); a loaded link has the countdown
// its file stored, which the caller sets.
struct LinkState {
    std::int16_t countdown = 1;    // m_ActivationDelay
    std::uint32_t old_flags = 0;   // m_OldFlags (link_old_flags)
    std::uint32_t object_flags = 0;  // state bits of m_ObjectFlags (ACTIVATEDLASTFRAME)

    bool operator==(const LinkState&) const = default;
};

// CKParameterOperation's binding (m_OperationFunction, m_HasOperationFunction):
// the function CKParameterOperation::Update found, by its number in the VM's
// type registry (value::TypeRegistry::add_operation; 0: none, as a new
// operation has), and whether it is called with the inputs swapped. Not in
// any mirror: CK writes it at load and Reconstruct, never in a file.
struct OperationState {
    std::uint32_t function = 0;
    bool swapped = false;

    bool operator==(const OperationState&) const = default;
};

// The records of behaviours, links and IOs: the state of the entry, and all
// the scheduler needs of the program, in the form CK's objects hold it: the
// addresses of other records instead of handles. sync() fills that part; a
// handle without state gives nullptr, and is left out of a list. It is not
// state: a copy of the store has none until it is synced, == and restore
// pass it over. A freed record loses its id, so a caller that kept the
// address across a block call can tell.
struct LinkRecord;
struct IoRecord;

// What CKBehavior::Execute does with a behaviour.
enum class Runs : std::uint8_t {
    Nothing,  // no USEFUNCTION and no graph data
    Block,    // USEFUNCTION: its function
    Graph,
};

struct BehaviorRecord : BehaviorState {
    program::BehaviorId id;
    own::NodeRecord* node = nullptr;
    Runs runs = Runs::Nothing;
    std::int32_t priority = 0;
    program::Kernel function;  // of a block; none for a graph flagged USEFUNCTION, which has no block data
    std::vector<IoRecord*> outputs;
    std::vector<LinkRecord*> links;
    std::vector<BehaviorRecord*> children;

    // The state bits of m_Flags (behavior_flags::StateMask), the interpreter's bookkeeping among them.
    std::uint32_t& flags() const { return node->flags; }
};

struct IoRecord {
    std::uint32_t* port = nullptr;  // state bits of m_ObjectFlags (active)
    bool input = false;  // CKBehaviorIO::GetType() == CK_BEHAVIORIO_IN
    BehaviorRecord* owner = nullptr;
    std::vector<LinkRecord*> links;
};

struct LinkRecord {
    own::Countdown* down = nullptr;
    std::uint32_t triggered = 0;     // m_OldFlags but for InDelayedList, which is down->waiting
    std::uint32_t object_flags = 0;

    LinkState state() const {
        return {down->left, triggered | (down->waiting ? program::link_old_flags::InDelayedList : 0u), object_flags};
    }
    LinkRecord& operator=(const LinkState& s) {
        *down = {s.countdown, static_cast<std::uint16_t>((s.old_flags & program::link_old_flags::InDelayedList) != 0)};
        triggered = s.old_flags & ~program::link_old_flags::InDelayedList;
        object_flags = s.object_flags;
        return *this;
    }

    std::int16_t initial_delay = 0;
    program::LinkId id;
    IoRecord* start = nullptr;
    IoRecord* end = nullptr;
};

// The value a new parameter starts with, as the caller knows it (the
// parameter type table is not part of this module): CKParameter::m_Buffer,
// m_Size bytes in CK's layout.
struct InitialValue {
    std::vector<std::uint8_t> bytes;

    bool operator==(const InitialValue&) const = default;
};

// The flags of a behaviour the scheduler reads.
inline constexpr std::uint32_t SchedulerFlags = program::behavior_flags::Active |
                                                program::behavior_flags::WaitsForMessage |
                                                program::behavior_flags::Reserved0;

// Gives the initial value of an output, local or operation output parameter.
// Without one every value starts empty, as a CKParameter of a type the
// parameter manager does not know (CKParameter::CKParameter: m_Size 0, no
// buffer).
using ParamInit = std::function<InitialValue(program::ParamId, const program::Param&)>;

// Whoever keeps something derived from the records learns here, and only here,
// that it no longer holds, or that what it has not written yet is wanted. A
// freed address may come back as another entry's record.
class ChangeListener {
public:
    // Store::add_script registered `script`.
    virtual void added(program::BehaviorId script) = 0;
    // `records`, sorted by address, once each. Called at the end of a sync that
    // changed anything.
    virtual void changed(std::span<const void* const> records) = 0;
    // Someone other than the graph executor is about to change what the
    // scheduler reads of `record` (a behaviour with its two lists, an IO or a
    // link); nullptr: of any record. `owner`: during whose own call this is no
    // news, as the graph executor reads it afterwards: the behaviour, the IO's
    // owner; none for a link and for RESERVED0.
    virtual void touched(const void* record, const BehaviorRecord* owner) = 0;
    // Someone is about to read all state of `record`; nullptr: of any record.
    virtual void reading(const void* record) = 0;

protected:
    ~ChangeListener() = default;
};

class Store {
public:
    // On state others work on too, which outlives the store; without: on its own.
    explicit Store(own::Nodes& nodes) : nodes_(&nodes) {}
    Store() : own_(std::make_unique<own::Nodes>()), nodes_(own_.get()) {}
    Store(const Store& o);
    Store& operator=(const Store&) = delete;  // restore() keeps the addresses

    // Brings the store level with the module: every live entry without state
    // gets its initial state (see sync in store.cpp), the state of every
    // freed entry goes, the program part of the records is filled anew, and the
    // registered roots whose entry was freed are forgotten. `init` gives the
    // values of the new parameters. Call it after every edit of the module.
    void sync(const program::Module& m, const ParamInit& init = {});
    // The listener outlives its use here; none by default. A copy has none.
    void set_listener(ChangeListener* listener) { listener_ = listener; }

    // Registers a root script, whose graph state mirror can then be taken
    // (mirror.hpp), and syncs. False, and nothing changes, when `root` is not
    // a valid behaviour, has a live parent (itself included), or is
    // registered already. A deleted parent counts as none
    // (CKBehavior::GetParent). A registered root stays registered until its
    // entry is freed.
    bool add_script(const program::Module& m, program::BehaviorId root, const ParamInit& init = {});
    bool has_script(program::BehaviorId root) const;

    // Puts back the state of a copy of this store, in place: a value of the
    // same size keeps its address, and so does every world row. False, and
    // nothing changes, when the copy has other entries (another number, kind
    // or generation with state), other registered roots, or world rows the
    // world cannot take back (World::restore).
    bool restore(const Store& saved);

    // State of one entry; nullptr when the handle is empty, stale, of another
    // kind, or the entry is newer than the last sync. The records that can be
    // written are the graph executor's; everybody else writes what a scheduler
    // reads through the functions below, which tell the listener. A reader of
    // the lists, of a link or of RESERVED0 calls look() first.
    const BehaviorRecord* behavior(program::BehaviorId id) const { return find<BehaviorRecord>(id); }
    BehaviorRecord* behavior(program::BehaviorId id) { return find<BehaviorRecord>(id); }
    const std::uint32_t* io(program::IoId id) const { return nodes_->port(id); }
    const LinkRecord* link(program::LinkId id) const { return find<LinkRecord>(id); }
    LinkRecord* link(program::LinkId id) { return find<LinkRecord>(id); }
    std::uint32_t* param_in(program::ParamInId id) const { return nodes_->bits(id); }
    const own::ParamValue* param(program::ParamId id) const { return nodes_->value(id); }
    std::uint32_t* param_flags(program::ParamId id) {
        own::ParamValue* s = nodes_->value(id);
        return s ? &s->bits : nullptr;
    }
    const OperationState* operation(program::OperationId id) const { return find<OperationState>(id); }
    OperationState* operation(program::OperationId id) { return find<OperationState>(id); }

    // CKBehavior::ModifyFlags on the state bits.
    void modify_flags(program::BehaviorId b, std::uint32_t add, std::uint32_t remove);
    void set_io(program::IoId io, std::uint32_t bits);
    void set_link(program::LinkId link, const LinkState& state);
    void set_lists(program::BehaviorId graph, std::vector<program::LinkId> delayed,
                   std::vector<program::BehaviorId> stack);
    // For the listener (ChangeListener::touched, reading).
    void touch(const void* record, const BehaviorRecord* owner) const {
        if (listener_)
            listener_->touched(record, owner);
    }
    void look(const void* record) const {
        if (listener_)
            listener_->reading(record);
    }

    // A parameter's value bytes; nullopt when it has no state.
    std::optional<std::span<const std::uint8_t>> value(program::ParamId id) const;
    // The value for writing in place, as raw bytes; empty when it has no
    // state or the value is empty (use value() to tell the two apart).
    std::span<std::uint8_t> value_mut(program::ParamId id);
    // Replaces the value bytes, without propagation; any size, an empty span
    // empties the value. Bytes of the same size are written in place. False
    // when it has no state.
    //
    // This is the raw layer. CK's rules on top of it are the value module's
    // (S6): CKParameter::SetValue only resizes for a size > 0 that differs,
    // and a "myself" local refuses GetWriteDataPtr, SetValue, CopyValue and
    // SetStringValue (CKParameterLocal).
    bool set_value_raw(program::ParamId id, std::span<const std::uint8_t> bytes);

    // The state parts of edits (edits.hpp calls them; graph-bytecode.md 8.1).
    // An entry without state (a stale handle, or one the store was not synced
    // with) is left alone.
    //
    // CKBehavior::AddSubBehaviorLink clears CKBL_OLD_IN_DELAYED_LIST on the
    // link (CKBehavior.cpp), before AddIfNotHere, so also on a link the graph
    // already lists.
    void clear_in_delayed_list(program::LinkId link);
    // CKBehavior::RemoveSubBehaviorLink (both overloads) also takes the link
    // out of the graph's delayed list m_Links: the first occurrence
    // (XArray::Remove). The link keeps CKBL_OLD_IN_DELAYED_LIST.
    void remove_delayed(program::BehaviorId graph, program::LinkId link);
    // CKParameter::SetType's full rebuild: the value becomes `bytes` (the new
    // type's default value).
    void reset_value(program::ParamId p, std::span<const std::uint8_t> bytes);
    // The end of CKParameterLocal::SetAsMyselfParameter(TRUE): the CK_ID of
    // the owner behaviour's owner object goes into the first four bytes,
    // little endian, when the value has at least four (0 when the owner is
    // not a behaviour or its object is not declared: CKContext::GetObject
    // gives NULL).
    void write_myself(const program::Module& m, program::ParamId local);

    // The world area (world.hpp): covered by copy, == and restore.
    const World& world() const { return world_; }
    World& world() { return world_; }

    bool operator==(const Store& o) const;

private:
    // One entry number: where its record is; a parameter has none (nodes_). Generation 0: the entry has no state.
    struct Slot {
        program::Kind kind = program::Kind::Prototype;
        std::uint32_t generation = 0;
        void* state = nullptr;  // in the pool of its kind

        bool same_entry(const Slot& o) const { return kind == o.kind && generation == o.generation; }
    };

    template <typename S>
    static constexpr program::Kind KindOf = std::is_same_v<S, BehaviorRecord>   ? program::Kind::Behavior
                                            : std::is_same_v<S, IoRecord>       ? program::Kind::Io
                                            : std::is_same_v<S, LinkRecord>     ? program::Kind::Link
                                                                                : program::Kind::Operation;

    // The state of kind S of an entry; nullptr when it has none.
    template <typename S>
    const S* find(program::Ref ref) const {
        if (ref.index >= slots_.size())
            return nullptr;
        const Slot& s = slots_[ref.index];
        return s.generation == ref.generation && s.kind == KindOf<S> ? static_cast<const S*>(s.state) : nullptr;
    }
    template <typename S>
    S* find(program::Ref ref) {
        return const_cast<S*>(std::as_const(*this).find<S>(ref));
    }

    // Calls f with the pool of the slot's kind and the record it points to; not for a parameter.
    template <typename Self, typename F>
    static void visit(Self& self, const Slot& s, F&& f);

    void fill_records(const program::Module& m, std::vector<const void*>& changed);
    void find_state(const Slot& s, program::Ref entry);  // the record's addresses in nodes_
    template <typename R, typename Id>
    bool fill(std::vector<R*>& records, const std::vector<Id>& ids);

    std::unique_ptr<own::Nodes> own_;  // none: the caller's
    own::Nodes* nodes_;
    std::vector<Slot> slots_;  // by entry number
    own::NodeRecord gone_;     // the flags of a freed behaviour: an Execute of it in progress still writes them
    // One pool per kind: the scheduler reads the state of every link of a
    // graph and of its start at every Execute, so they lie side by side.
    program::Pool<BehaviorRecord> behaviors_;
    program::Pool<IoRecord> ios_;
    program::Pool<LinkRecord> links_;
    program::Pool<OperationState> operations_;
    std::vector<program::BehaviorId> roots_;  // registered, in order of registration
    World world_;
    ChangeListener* listener_ = nullptr;
};

}  // namespace reck2::state
