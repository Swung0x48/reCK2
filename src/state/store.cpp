#include "reck2/state/store.hpp"

#include <algorithm>
#include <cstddef>
#include <optional>
#include <utility>

#include "reck2/program/flags.hpp"
#include "reck2/state/mirror.hpp"

namespace reck2::state {

using program::Kind;
using program::Module;
using program::NoIndex;

namespace {

// The CK_ID a "myself" local holds (CKParameterLocal::SetAsMyselfParameter):
// the owner behaviour's owner object, 0 when the parameter's owner is not a
// behaviour or the object is not declared.
std::uint32_t myself_id(const Module& m, const program::Param& p) {
    const program::Behavior* owner = m.behavior(m.as_behavior(p.owner));
    if (!owner || !m.object(owner->owner_object))
        return 0;
    return owner->owner_object;
}

// The kind of entry a walk position holds. A decoded list keeps references
// as the file has them, so a position can name an entry of another kind;
// such an entry gets no state there.
Kind expected_kind(ItemKind k) {
    switch (k) {
    case ItemKind::BehaviorFlags:
    case ItemKind::GraphBookkeeping:
        return Kind::Behavior;
    case ItemKind::InputIo:
    case ItemKind::OutputIo:
        return Kind::Io;
    case ItemKind::Link:
        return Kind::Link;
    case ItemKind::LocalParam:
    case ItemKind::OutputParam:
    case ItemKind::OperationOutput:
        return Kind::Param;
    case ItemKind::InputParam:
    case ItemKind::TargetParam:
    case ItemKind::OperationInput:
        return Kind::ParamIn;
    }
    return Kind::Prototype;  // not reached
}

}  // namespace

bool Store::add_script(const Module& m, program::BehaviorId root, const ParamInit& init) {
    const program::Behavior* r = m.behavior(root);
    // A root has no parent: CKBehavior::GetParent is GetObject(m_BehParent),
    // NULL for a deleted parent, non-NULL for both members of a parent cycle
    // and for a behaviour that is its own parent.
    if (!r || m.behavior(r->parent) || block_of(root) != NoIndex)
        return false;
    if (locations_.size() < m.entry_count())
        locations_.resize(m.entry_count());

    const auto block = static_cast<std::uint32_t>(blocks_.size());
    ScriptState s;
    s.root = root;
    s.structure_version = r->structure_version;

    // Only the entries of the walk get state here. Entries the scheduler can
    // reach outside it have none; spec sections 8.1 and 9.
    for (const ItemRef& item : walk(m, root)) {
        const program::Ref entry = item.entry;
        const std::optional<Kind> kind = m.kind(entry);
        if (!kind || *kind != expected_kind(item.kind))
            continue;  // empty or stale handle, or an entry of another kind in a list
        Location& loc = locations_[entry.index];
        if (loc.block != NoIndex && loc.generation == entry.generation)
            continue;  // already has state, here or in another root's block
        loc = Location{*kind, entry.generation, block, 0};
        switch (*kind) {
        case Kind::Behavior:
            loc.slot = static_cast<std::uint32_t>(s.behaviors.size());
            s.behaviors.emplace_back();
            break;
        case Kind::Io:
            loc.slot = static_cast<std::uint32_t>(s.ios.size());
            s.ios.push_back(0);
            break;
        case Kind::Link:
            loc.slot = static_cast<std::uint32_t>(s.links.size());
            s.links.emplace_back();
            break;
        case Kind::ParamIn:
            loc.slot = static_cast<std::uint32_t>(s.param_ins.size());
            s.param_ins.push_back(0);
            break;
        case Kind::Param: {
            const program::ParamId id = m.as_param(entry);
            const program::Param& p = *m.param(id);
            InitialValue v = init ? init(id, p) : InitialValue{};
            // Only a local has a "myself" meaning (CKParameterLocal::
            // SetAsMyselfParameter); on an output the bit is just a flag.
            if (p.cls == program::ParamClass::Local && (p.object_flags & program::object_flags::ParamThis) &&
                v.bytes.size() >= 4) {
                const std::uint32_t object = myself_id(m, p);
                for (int i = 0; i < 4; ++i)
                    v.bytes[static_cast<std::size_t>(i)] = static_cast<std::uint8_t>(object >> (8 * i));
            }
            ParamSlot slot;
            slot.variable = v.variable;
            if (v.variable) {
                slot.offset = static_cast<std::uint32_t>(s.variable_bytes.size());
                s.variable_bytes.push_back(std::move(v.bytes));
            } else {
                slot.offset = static_cast<std::uint32_t>(s.fixed_bytes.size());
                slot.size = static_cast<std::uint32_t>(v.bytes.size());
                s.fixed_bytes.insert(s.fixed_bytes.end(), v.bytes.begin(), v.bytes.end());
            }
            loc.slot = static_cast<std::uint32_t>(s.params.size());
            s.params.push_back(slot);
            break;
        }
        case Kind::Operation:
        case Kind::Prototype:
            break;  // no state of their own
        }
    }
    blocks_.push_back(std::move(s));
    return true;
}

std::uint32_t Store::block_of(program::BehaviorId root) const {
    for (std::size_t i = 0; i < blocks_.size(); ++i)
        if (blocks_[i].root == root)
            return static_cast<std::uint32_t>(i);
    return NoIndex;
}

const ScriptState* Store::script(program::BehaviorId root) const {
    const std::uint32_t b = block_of(root);
    return b == NoIndex ? nullptr : &blocks_[b];
}

bool Store::restore(const ScriptState& saved) {
    const std::uint32_t b = block_of(saved.root);
    if (b == NoIndex)
        return false;
    ScriptState& s = blocks_[b];
    // The locations point into the block by slot, so the slot arrays must
    // have the layout the block was built with.
    if (saved.structure_version != s.structure_version || saved.behaviors.size() != s.behaviors.size() ||
        saved.ios.size() != s.ios.size() || saved.links.size() != s.links.size() ||
        saved.param_ins.size() != s.param_ins.size() || saved.params.size() != s.params.size() ||
        saved.fixed_bytes.size() != s.fixed_bytes.size())
        return false;
    s = saved;
    return true;
}

const Store::Location* Store::find(program::Ref ref, Kind kind) const {
    if (ref.index >= locations_.size())
        return nullptr;
    const Location& loc = locations_[ref.index];
    if (loc.block == NoIndex || loc.kind != kind || loc.generation != ref.generation)
        return nullptr;
    return &loc;
}

const BehaviorState* Store::behavior(program::BehaviorId id) const {
    const Location* loc = find(id, Kind::Behavior);
    return loc ? &blocks_[loc->block].behaviors[loc->slot] : nullptr;
}

BehaviorState* Store::behavior(program::BehaviorId id) {
    return const_cast<BehaviorState*>(std::as_const(*this).behavior(id));
}

const std::uint32_t* Store::io(program::IoId id) const {
    const Location* loc = find(id, Kind::Io);
    return loc ? &blocks_[loc->block].ios[loc->slot] : nullptr;
}

std::uint32_t* Store::io(program::IoId id) {
    return const_cast<std::uint32_t*>(std::as_const(*this).io(id));
}

const LinkState* Store::link(program::LinkId id) const {
    const Location* loc = find(id, Kind::Link);
    return loc ? &blocks_[loc->block].links[loc->slot] : nullptr;
}

LinkState* Store::link(program::LinkId id) {
    return const_cast<LinkState*>(std::as_const(*this).link(id));
}

const std::uint32_t* Store::param_in(program::ParamInId id) const {
    const Location* loc = find(id, Kind::ParamIn);
    return loc ? &blocks_[loc->block].param_ins[loc->slot] : nullptr;
}

std::uint32_t* Store::param_in(program::ParamInId id) {
    return const_cast<std::uint32_t*>(std::as_const(*this).param_in(id));
}

const ParamSlot* Store::param(program::ParamId id) const {
    const Location* loc = find(id, Kind::Param);
    return loc ? &blocks_[loc->block].params[loc->slot] : nullptr;
}

std::uint32_t* Store::param_flags(program::ParamId id) {
    const ParamSlot* slot = std::as_const(*this).param(id);
    return slot ? &const_cast<ParamSlot*>(slot)->object_flags : nullptr;
}

std::optional<std::span<const std::uint8_t>> Store::value(program::ParamId id) const {
    const Location* loc = find(id, Kind::Param);
    if (!loc)
        return std::nullopt;
    const ScriptState& s = blocks_[loc->block];
    const ParamSlot& slot = s.params[loc->slot];
    if (slot.variable)
        return std::span<const std::uint8_t>(s.variable_bytes[slot.offset]);
    return std::span<const std::uint8_t>(s.fixed_bytes).subspan(slot.offset, slot.size);
}

std::span<std::uint8_t> Store::value_mut(program::ParamId id) {
    const std::optional<std::span<const std::uint8_t>> v = std::as_const(*this).value(id);
    if (!v)
        return {};
    return {const_cast<std::uint8_t*>(v->data()), v->size()};
}

bool Store::set_value_raw(program::ParamId id, std::span<const std::uint8_t> bytes) {
    const Location* loc = find(id, Kind::Param);
    if (!loc)
        return false;
    ScriptState& s = blocks_[loc->block];
    ParamSlot& slot = s.params[loc->slot];
    if (!slot.variable && slot.size == bytes.size()) {
        std::copy(bytes.begin(), bytes.end(), s.fixed_bytes.begin() + static_cast<std::ptrdiff_t>(slot.offset));
        return true;
    }
    if (!slot.variable) {
        // The fixed area keeps its old bytes (unused now), so other slots and
        // pointers into it stay where they are.
        slot.variable = true;
        slot.offset = static_cast<std::uint32_t>(s.variable_bytes.size());
        slot.size = 0;
        s.variable_bytes.emplace_back();
    }
    s.variable_bytes[slot.offset].assign(bytes.begin(), bytes.end());
    return true;
}

}  // namespace reck2::state
