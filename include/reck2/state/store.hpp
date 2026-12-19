#pragma once

// Script state (docs/spec/graph-bytecode.md sections 2 and 8): every state
// field of the entries of a program, kept per root script in one block. A
// Store belongs to one VM; nothing here is global.
//
// Each entry's state is stored once, in the block of the first root script
// whose walk reaches it (the walk of the graph state mirror, mirror.hpp). CK
// keeps the state in the object itself, so an entry that sits in the lists of
// two roots (AddSubBehavior does not take a child out of its old graph) has
// one state; the mirror of either root reads that one state. Only the
// entries a walk reaches, at a position of their kind, have state. Entries
// the scheduler can reach outside every walk have none: a link
// RemoveSubBehaviorLink left in an IO's list, a walked link whose end IO and
// its owner RemoveSubBehavior(int) took out of the children list, and what
// such links lead to. What the scheduler does with them is open (spec
// section 9).
//
// Not stored: CKBehavior::m_LastExecutionTime (profiling only, depends on the
// clock). The graph's iterator stack is stored as the queued entries; its size
// is m_BehaviorIteratorIndex.

#include <cstdint>
#include <functional>
#include <optional>
#include <span>
#include <vector>

#include "reck2/program/ids.hpp"
#include "reck2/program/program.hpp"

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

// The value a parameter starts with, as the caller knows it (the parameter
// type table is not part of this module): CKParameter::m_Buffer, m_Size bytes
// in CK's layout. `variable` marks a type whose size changes (strings,
// buffers); such a value is kept outside the block's fixed-size area.
struct InitialValue {
    std::vector<std::uint8_t> bytes;
    bool variable = false;

    bool operator==(const InitialValue&) const = default;
};

// Gives the initial value of an output, local or operation output parameter.
// Without one every value starts empty, as a CKParameter of a type the
// parameter manager does not know (CKParameter::CKParameter: m_Size 0, no
// buffer).
using ParamInit = std::function<InitialValue(program::ParamId, const program::Param&)>;

// A parameter's place in its block.
struct ParamSlot {
    std::uint32_t object_flags = 0;  // state bits of m_ObjectFlags (DISABLED, DELETEAFTERUSE)
    bool variable = false;
    std::uint32_t offset = 0;  // into fixed_bytes, or index into variable_bytes
    std::uint32_t size = 0;    // fixed only

    bool operator==(const ParamSlot&) const = default;
};

// The state of one root script, in one block. Copy it to keep it, give it to
// Store::restore to put it back, compare it with ==. == compares the storage,
// placement included: two blocks with the same live state can differ (a value
// moved to the variable area, scripts added in another order); the mirror is
// the comparison that does not depend on that history.
struct ScriptState {
    program::BehaviorId root;
    std::uint32_t structure_version = 0;  // the root's version when the block was built

    std::vector<BehaviorState> behaviors;
    std::vector<std::uint32_t> ios;        // state bits of the IO's m_ObjectFlags (active)
    std::vector<LinkState> links;
    std::vector<std::uint32_t> param_ins;  // state bits of the input's m_ObjectFlags (DISABLED)
    std::vector<ParamSlot> params;
    std::vector<std::uint8_t> fixed_bytes;  // fixed-size values, back to back
    std::vector<std::vector<std::uint8_t>> variable_bytes;

    bool operator==(const ScriptState&) const = default;
};

class Store {
public:
    // Builds the block of a root script from the program and the initial
    // values, and returns true. Entries the walk reaches that already have
    // state (in another root's block) keep it. False when `root` is not a
    // valid behaviour, has a live parent (itself included), or already has a
    // block. A deleted parent counts as none (CKBehavior::GetParent).
    //
    // Initial state: all state bits clear, link countdowns 1, values from
    // `init`. A local parameter (ParamClass::Local) flagged "myself"
    // (object_flags::ParamThis) then gets its owner object's CK_ID in its
    // first four bytes, little endian, when it has at least four, as
    // CKParameterLocal::SetAsMyselfParameter writes it; 0 when the owner is an
    // operation or an undeclared object (CKContext::GetObject gives NULL).
    bool add_script(const program::Module& m, program::BehaviorId root, const ParamInit& init = {});

    // The block of a root; nullptr when it has none. The pointer, and those
    // the accessors below give, stay valid until the next add_script; a
    // restore can move value storage (value and value_mut spans).
    const ScriptState* script(program::BehaviorId root) const;
    // Puts a copy of a block back. False, and nothing changes, when its root
    // has no block or the copy has another layout (structure version or the
    // size of a slot array or of the fixed area differs).
    bool restore(const ScriptState& saved);

    // State of one entry; nullptr when the handle is empty, stale, of another
    // kind, or the entry has no state (no root's walk reached it).
    const BehaviorState* behavior(program::BehaviorId id) const;
    BehaviorState* behavior(program::BehaviorId id);
    const std::uint32_t* io(program::IoId id) const;
    std::uint32_t* io(program::IoId id);
    const LinkState* link(program::LinkId id) const;
    LinkState* link(program::LinkId id);
    const std::uint32_t* param_in(program::ParamInId id) const;
    std::uint32_t* param_in(program::ParamInId id);
    const ParamSlot* param(program::ParamId id) const;
    std::uint32_t* param_flags(program::ParamId id);

    // A parameter's value bytes; nullopt when it has no state. The data stays
    // where it is until a write changes its size.
    std::optional<std::span<const std::uint8_t>> value(program::ParamId id) const;
    // The value for writing in place, as raw bytes; empty when it has no
    // state or the value is empty (use value() to tell the two apart).
    std::span<std::uint8_t> value_mut(program::ParamId id);
    // Replaces the value bytes, without propagation; any size, an empty span
    // empties the value. A fixed-size value that changes size moves to the
    // variable area. False when it has no state.
    //
    // This is the raw layer. CK's rules on top of it are the value module's
    // (S6): CKParameter::SetValue only resizes for a size > 0 that differs,
    // and a "myself" local refuses GetWriteDataPtr, SetValue, CopyValue and
    // SetStringValue (CKParameterLocal).
    bool set_value_raw(program::ParamId id, std::span<const std::uint8_t> bytes);

    bool operator==(const Store&) const = default;

private:
    struct Location {
        program::Kind kind = program::Kind::Behavior;
        std::uint32_t generation = 0;
        std::uint32_t block = program::NoIndex;  // NoIndex: no state
        std::uint32_t slot = 0;

        bool operator==(const Location&) const = default;
    };

    const Location* find(program::Ref ref, program::Kind kind) const;
    std::uint32_t block_of(program::BehaviorId root) const;

    std::vector<ScriptState> blocks_;
    std::vector<Location> locations_;  // by entry number
};

}  // namespace reck2::state
