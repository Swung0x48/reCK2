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

void put_myself_id(const Module& m, const program::Param& p, std::vector<std::uint8_t>& value) {
    if (value.size() < 4)
        return;
    const std::uint32_t object = myself_id(m, p);
    for (std::size_t i = 0; i < 4; ++i)
        value[i] = static_cast<std::uint8_t>(object >> (8 * i));
}

// The kind of entry a walk position holds. A decoded list keeps references
// as the file has them, so a position can name an entry of another kind;
// such an entry is not reached there.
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

// The state a new entry starts with (graph-bytecode.md 8.1): every state bit
// clear (CKObject::CKObject sets only VISIBLE, CKBehavior::CKBehavior only
// program bits of m_Flags), no delayed link and an empty iterator stack (a
// new BehaviorGraphData), a link countdown of 1 and m_OldFlags 0
// (CKBehaviorLink::CKBehaviorLink), a value from `init`
// (CKParameter::CKParameter: DefaultSize zero bytes). A local that is
// flagged "myself" when it appears is a loaded one: CKParameterLocal::Load
// calls SetAsMyselfParameter(TRUE), which writes its owner's CK_ID. Only a
// local has that meaning; on an output the bit is just a flag.
void Store::sync(const Module& m, const ParamInit& init) {
    while (entries_.size() < m.entry_count())
        entries_.emplace_back();
    for (std::uint32_t i = 0; i < m.entry_count(); ++i) {
        const program::Ref e = m.entry(i);
        const std::optional<Kind> kind = m.kind(e);
        Entry& s = entries_[i];
        s.reached = false;
        if (!kind || *kind == Kind::Prototype) {
            if (s.live)
                s = Entry{};  // freed: its state goes with it
            continue;
        }
        if (s.live && s.kind == *kind && s.generation == e.generation)
            continue;
        s = Entry{};
        s.live = true;
        s.kind = *kind;
        s.generation = e.generation;
        if (*kind == Kind::Param) {
            const program::ParamId id = m.as_param(e);
            const program::Param& p = *m.param(id);
            s.param.value = init ? init(id, p).bytes : std::vector<std::uint8_t>{};
            if (p.cls == program::ParamClass::Local && (p.object_flags & program::object_flags::ParamThis))
                put_myself_id(m, p, s.param.value);
        }
    }

    std::erase_if(roots_, [&m](program::BehaviorId r) { return !m.behavior(r); });
    for (const program::BehaviorId root : roots_) {
        for (const ItemRef& item : walk(m, root)) {
            if (m.kind(item.entry) == expected_kind(item.kind))
                entries_[item.entry.index].reached = true;
        }
    }
}

bool Store::add_script(const Module& m, program::BehaviorId root, const ParamInit& init) {
    const program::Behavior* r = m.behavior(root);
    // A root has no parent: CKBehavior::GetParent is GetObject(m_BehParent),
    // NULL for a deleted parent, non-NULL for both members of a parent cycle
    // and for a behaviour that is its own parent.
    if (!r || m.behavior(r->parent) || has_script(root))
        return false;
    roots_.push_back(root);
    sync(m, init);
    return true;
}

bool Store::has_script(program::BehaviorId root) const {
    return std::find(roots_.begin(), roots_.end(), root) != roots_.end();
}

bool Store::restore(const Store& saved) {
    if (saved.entries_.size() != entries_.size() || saved.roots_ != roots_)
        return false;
    for (std::size_t i = 0; i < entries_.size(); ++i) {
        const Entry& a = entries_[i];
        const Entry& b = saved.entries_[i];
        if (a.live != b.live || (a.live && (a.kind != b.kind || a.generation != b.generation)))
            return false;
    }
    // Reach is not state: it comes from the program at the last sync and
    // stays as it is.
    for (std::size_t i = 0; i < entries_.size(); ++i) {
        Entry& to = entries_[i];
        const Entry& from = saved.entries_[i];
        to.behavior = from.behavior;
        to.io = from.io;
        to.link = from.link;
        to.param_in = from.param_in;
        to.param.object_flags = from.param.object_flags;
        if (to.param.value.size() == from.param.value.size())
            std::copy(from.param.value.begin(), from.param.value.end(), to.param.value.begin());
        else
            to.param.value = from.param.value;
    }
    return true;
}

const Store::Entry* Store::any(program::Ref ref, Kind kind) const {
    if (ref.index >= entries_.size())
        return nullptr;
    const Entry& s = entries_[ref.index];
    if (!s.live || s.kind != kind || s.generation != ref.generation)
        return nullptr;
    return &s;
}

Store::Entry* Store::any(program::Ref ref, Kind kind) {
    return const_cast<Entry*>(std::as_const(*this).any(ref, kind));
}

const Store::Entry* Store::find(program::Ref ref, Kind kind) const {
    const Entry* s = any(ref, kind);
    return s && s->reached ? s : nullptr;
}

Store::Entry* Store::find(program::Ref ref, Kind kind) {
    return const_cast<Entry*>(std::as_const(*this).find(ref, kind));
}

const BehaviorState* Store::behavior(program::BehaviorId id) const {
    const Entry* s = find(id, Kind::Behavior);
    return s ? &s->behavior : nullptr;
}

BehaviorState* Store::behavior(program::BehaviorId id) {
    Entry* s = find(id, Kind::Behavior);
    return s ? &s->behavior : nullptr;
}

const std::uint32_t* Store::io(program::IoId id) const {
    const Entry* s = find(id, Kind::Io);
    return s ? &s->io : nullptr;
}

std::uint32_t* Store::io(program::IoId id) {
    Entry* s = find(id, Kind::Io);
    return s ? &s->io : nullptr;
}

const LinkState* Store::link(program::LinkId id) const {
    const Entry* s = find(id, Kind::Link);
    return s ? &s->link : nullptr;
}

LinkState* Store::link(program::LinkId id) {
    Entry* s = find(id, Kind::Link);
    return s ? &s->link : nullptr;
}

const std::uint32_t* Store::param_in(program::ParamInId id) const {
    const Entry* s = find(id, Kind::ParamIn);
    return s ? &s->param_in : nullptr;
}

std::uint32_t* Store::param_in(program::ParamInId id) {
    Entry* s = find(id, Kind::ParamIn);
    return s ? &s->param_in : nullptr;
}

const ParamState* Store::param(program::ParamId id) const {
    const Entry* s = find(id, Kind::Param);
    return s ? &s->param : nullptr;
}

std::uint32_t* Store::param_flags(program::ParamId id) {
    Entry* s = find(id, Kind::Param);
    return s ? &s->param.object_flags : nullptr;
}

std::optional<std::span<const std::uint8_t>> Store::value(program::ParamId id) const {
    const Entry* s = find(id, Kind::Param);
    if (!s)
        return std::nullopt;
    return std::span<const std::uint8_t>(s->param.value);
}

std::span<std::uint8_t> Store::value_mut(program::ParamId id) {
    Entry* s = find(id, Kind::Param);
    if (!s)
        return {};
    return std::span<std::uint8_t>(s->param.value);
}

namespace {

// Bytes of the same size go in place (the address rule); others replace the value.
void assign_value(std::vector<std::uint8_t>& value, std::span<const std::uint8_t> bytes) {
    if (value.size() == bytes.size())
        std::copy(bytes.begin(), bytes.end(), value.begin());
    else
        value.assign(bytes.begin(), bytes.end());
}

}  // namespace

bool Store::set_value_raw(program::ParamId id, std::span<const std::uint8_t> bytes) {
    Entry* s = find(id, Kind::Param);
    if (!s)
        return false;
    assign_value(s->param.value, bytes);
    return true;
}

void Store::clear_in_delayed_list(program::LinkId link) {
    if (Entry* s = any(link, Kind::Link))
        s->link.old_flags &= ~link_old_flags::InDelayedList;
}

void Store::remove_delayed(program::BehaviorId graph, program::LinkId link) {
    Entry* s = any(graph, Kind::Behavior);
    if (!s)
        return;
    std::vector<program::LinkId>& delayed = s->behavior.delayed;
    if (const auto it = std::find(delayed.begin(), delayed.end(), link); it != delayed.end())
        delayed.erase(it);
}

void Store::reset_value(program::ParamId p, std::span<const std::uint8_t> bytes) {
    if (Entry* s = any(p, Kind::Param))
        assign_value(s->param.value, bytes);
}

void Store::write_myself(const Module& m, program::ParamId local) {
    Entry* s = any(local, Kind::Param);
    const program::Param* p = m.param(local);
    if (s && p)
        put_myself_id(m, *p, s->param.value);
}

}  // namespace reck2::state
