#pragma once

// Script state (docs/spec/graph-bytecode.md sections 2 and 8): every state
// field of the entries of a program. A Store belongs to one VM; nothing here
// is global.
//
// An entry has its state from its creation until it is freed, as a CK object
// carries its own fields (n1-handles.md H2). The edit operations of the
// program module do not know the store, so the owner of both calls sync()
// after every edit: an entry the edit created gets its initial state there,
// a freed one loses its state. The rules by which an edit changes the state
// of existing entries are in edits.hpp.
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
// sit in a StableVector grown only at the end. A value's bytes stay for another
// reason, the in-place write of the same size (they live in a buffer of
// their own, which a moved record would take along).
//
// Not stored: CKBehavior::m_LastExecutionTime (profiling only, depends on the
// clock). The graph's iterator stack is stored as the queued entries; its size
// is m_BehaviorIteratorIndex.

#include <cstdint>
#include <functional>
#include <utility>
#include <optional>
#include <span>
#include <vector>

#include "reck2/program/ids.hpp"
#include "reck2/program/program.hpp"
#include "reck2/program/stable.hpp"
#include "reck2/state/world.hpp"

namespace reck2::state {

// CKBehaviorLink::m_OldFlags bits (CKBehaviorLink.h).
namespace link_old_flags {
inline constexpr std::uint32_t InDelayedList = 0x00000001;
inline constexpr std::uint32_t TriggeredThisFrame = 0x00000002;
}  // namespace link_old_flags

// CKBehavior state.
struct BehaviorState {
    std::uint32_t flags = 0;  // the state bits of m_Flags (behavior_flags::StateMask)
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

// CKParameter state of an output, local or operation output parameter.
struct ParamState {
    std::uint32_t object_flags = 0;  // state bits of m_ObjectFlags (DISABLED, DELETEAFTERUSE)
    std::vector<std::uint8_t> value;  // m_Buffer, m_Size bytes in CK's layout

    bool operator==(const ParamState&) const = default;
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

// The value a new parameter starts with, as the caller knows it (the
// parameter type table is not part of this module): CKParameter::m_Buffer,
// m_Size bytes in CK's layout.
struct InitialValue {
    std::vector<std::uint8_t> bytes;

    bool operator==(const InitialValue&) const = default;
};

// Gives the initial value of an output, local or operation output parameter.
// Without one every value starts empty, as a CKParameter of a type the
// parameter manager does not know (CKParameter::CKParameter: m_Size 0, no
// buffer).
using ParamInit = std::function<InitialValue(program::ParamId, const program::Param&)>;

class Store {
public:
    // Brings the store level with the module: every live entry without state
    // gets its initial state (see sync in store.cpp), the state of every
    // freed entry goes, and the registered roots whose entry was freed are
    // forgotten. `init` gives the values of the new parameters. Call it after
    // every edit of the module.
    void sync(const program::Module& m, const ParamInit& init = {});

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
    // kind, or the entry is newer than the last sync.
    const BehaviorState* behavior(program::BehaviorId id) const;
    BehaviorState* behavior(program::BehaviorId id);
    const std::uint32_t* io(program::IoId id) const;
    std::uint32_t* io(program::IoId id);
    const LinkState* link(program::LinkId id) const;
    LinkState* link(program::LinkId id);
    const std::uint32_t* param_in(program::ParamInId id) const;
    std::uint32_t* param_in(program::ParamInId id);
    const ParamState* param(program::ParamId id) const;
    std::uint32_t* param_flags(program::ParamId id);
    const OperationState* operation(program::OperationId id) const;
    OperationState* operation(program::OperationId id);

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

    bool operator==(const Store&) const = default;

private:
    // The state of one entry number. Only the record of its kind is used.
    struct Entry {
        bool live = false;  // has state
        program::Kind kind = program::Kind::Behavior;
        std::uint32_t generation = 0;
        BehaviorState behavior;
        std::uint32_t io = 0;  // state bits of the IO's m_ObjectFlags (active)
        LinkState link;
        std::uint32_t param_in = 0;  // state bits of the input's m_ObjectFlags (DISABLED)
        ParamState param;
        OperationState operation;

        bool operator==(const Entry&) const = default;
    };

    // The entry's state; nullptr when it has none.
    const Entry* find(program::Ref ref, program::Kind kind) const;
    Entry* find(program::Ref ref, program::Kind kind);

    // By entry number. A StableVector, grown only at the end, keeps every record
    // where it is (the address rule above; a value's bytes stay through the
    // in-place write, see set_value_raw).
    program::StableVector<Entry> entries_;
    std::vector<program::BehaviorId> roots_;  // registered, in order of registration
    World world_;
};

inline const Store::Entry* Store::find(program::Ref ref, program::Kind kind) const {
    if (ref.index >= entries_.size())
        return nullptr;
    const Entry& s = entries_[ref.index];
    if (!s.live || s.kind != kind || s.generation != ref.generation)
        return nullptr;
    return &s;
}

inline Store::Entry* Store::find(program::Ref ref, program::Kind kind) {
    return const_cast<Entry*>(std::as_const(*this).find(ref, kind));
}

inline const BehaviorState* Store::behavior(program::BehaviorId id) const {
    const Entry* s = find(id, program::Kind::Behavior);
    return s ? &s->behavior : nullptr;
}

inline BehaviorState* Store::behavior(program::BehaviorId id) {
    Entry* s = find(id, program::Kind::Behavior);
    return s ? &s->behavior : nullptr;
}

inline const std::uint32_t* Store::io(program::IoId id) const {
    const Entry* s = find(id, program::Kind::Io);
    return s ? &s->io : nullptr;
}

inline std::uint32_t* Store::io(program::IoId id) {
    Entry* s = find(id, program::Kind::Io);
    return s ? &s->io : nullptr;
}

inline const LinkState* Store::link(program::LinkId id) const {
    const Entry* s = find(id, program::Kind::Link);
    return s ? &s->link : nullptr;
}

inline LinkState* Store::link(program::LinkId id) {
    Entry* s = find(id, program::Kind::Link);
    return s ? &s->link : nullptr;
}

inline const std::uint32_t* Store::param_in(program::ParamInId id) const {
    const Entry* s = find(id, program::Kind::ParamIn);
    return s ? &s->param_in : nullptr;
}

inline std::uint32_t* Store::param_in(program::ParamInId id) {
    Entry* s = find(id, program::Kind::ParamIn);
    return s ? &s->param_in : nullptr;
}

inline const ParamState* Store::param(program::ParamId id) const {
    const Entry* s = find(id, program::Kind::Param);
    return s ? &s->param : nullptr;
}

inline std::uint32_t* Store::param_flags(program::ParamId id) {
    Entry* s = find(id, program::Kind::Param);
    return s ? &s->param.object_flags : nullptr;
}

inline const OperationState* Store::operation(program::OperationId id) const {
    const Entry* s = find(id, program::Kind::Operation);
    return s ? &s->operation : nullptr;
}

inline OperationState* Store::operation(program::OperationId id) {
    Entry* s = find(id, program::Kind::Operation);
    return s ? &s->operation : nullptr;
}

}  // namespace reck2::state
