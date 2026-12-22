#include "reck2/state/store.hpp"

#include <algorithm>
#include <cstddef>
#include <optional>
#include <type_traits>
#include <utility>

#include "reck2/program/flags.hpp"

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

// Bytes of the same size go in place (the address rule); others replace the value.
void assign_value(std::vector<std::uint8_t>& value, std::span<const std::uint8_t> bytes) {
    if (value.size() == bytes.size())
        std::copy(bytes.begin(), bytes.end(), value.begin());
    else
        value.assign(bytes.begin(), bytes.end());
}

// The state of one record into another; its program part stays.
template <typename S>
void put_state(S& to, const S& from) {
    if constexpr (std::is_same_v<S, BehaviorRecord>) {
        static_cast<BehaviorState&>(to) = from;
    } else if constexpr (std::is_same_v<S, IoRecord>) {
        static_cast<IoState&>(to) = from;
    } else if constexpr (std::is_same_v<S, LinkRecord>) {
        static_cast<LinkState&>(to) = from;
    } else if constexpr (std::is_same_v<S, ParamState>) {
        to.object_flags = from.object_flags;
        assign_value(to.value, from.value);
    } else {
        to = from;
    }
}

}  // namespace

template <typename Self, typename F>
void Store::visit(Self& self, const Slot& s, F&& f) {
    switch (s.kind) {
    case Kind::Behavior: f(self.behaviors_, static_cast<BehaviorRecord*>(s.state)); break;
    case Kind::Io: f(self.ios_, static_cast<IoRecord*>(s.state)); break;
    case Kind::Link: f(self.links_, static_cast<LinkRecord*>(s.state)); break;
    case Kind::ParamIn: f(self.param_ins_, static_cast<ParamInState*>(s.state)); break;
    case Kind::Param: f(self.params_, static_cast<ParamState*>(s.state)); break;
    case Kind::Operation: f(self.operations_, static_cast<OperationState*>(s.state)); break;
    case Kind::Prototype: break;  // no state
    }
}

Store::Store(const Store& o) : slots_(o.slots_), roots_(o.roots_), world_(o.world_) {
    for (Slot& s : slots_)
        visit(*this, s, [&s](auto& pool, const auto* from) {
            auto* to = pool.add({});
            put_state(*to, *from);
            s.state = to;
        });
}

bool Store::operator==(const Store& o) const {
    if (slots_.size() != o.slots_.size() || roots_ != o.roots_ || !(world_ == o.world_))
        return false;
    for (std::size_t i = 0; i < slots_.size(); ++i) {
        bool same = slots_[i].same_entry(o.slots_[i]);
        if (same)
            visit(*this, slots_[i], [&](const auto&, const auto* a) {
                same = *a == *static_cast<decltype(a)>(o.slots_[i].state);
            });
        if (!same)
            return false;
    }
    return true;
}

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
    slots_.resize(m.entry_count());
    for (std::uint32_t i = 0; i < m.entry_count(); ++i) {
        const program::Ref e = m.entry(i);
        const Kind kind = m.kind(e).value_or(Kind::Prototype);
        Slot& s = slots_[i];
        const std::uint32_t generation = kind == Kind::Prototype ? 0 : e.generation;
        if (s.generation == generation)
            continue;
        visit(*this, s, [](auto& pool, auto* state) { pool.remove(state); });  // freed: its state goes with it
        s = {generation == 0 ? Kind::Prototype : kind, generation, nullptr};
        visit(*this, s, [&s](auto& pool, auto* none) { s.state = pool.add(std::remove_pointer_t<decltype(none)>{}); });
        if (kind != Kind::Param)
            continue;
        const program::ParamId id = m.as_param(e);
        const program::Param& p = *m.param(id);
        std::vector<std::uint8_t>& value = find<ParamState>(id)->value;
        value = init ? init(id, p).bytes : std::vector<std::uint8_t>{};
        if (p.cls == program::ParamClass::Local && (p.object_flags & program::object_flags::ParamThis))
            put_myself_id(m, p, value);
    }

    fill_records(m);
    std::erase_if(roots_, [&m](program::BehaviorId r) { return !m.behavior(r); });
}

template <typename R, typename Id>
void Store::fill(std::vector<R*>& records, const std::vector<Id>& ids) {
    records.clear();
    for (const Id id : ids)
        if (R* r = find<R>(id))
            records.push_back(r);
}

// Every record, not only the new ones: an edit changes the lists and ends of
// entries that stay.
void Store::fill_records(const Module& m) {
    for (std::uint32_t i = 0; i < slots_.size(); ++i) {
        const program::Ref e = m.entry(i);
        if (BehaviorRecord* b = find<BehaviorRecord>(e)) {
            b->id = m.as_behavior(e);
            b->entry = m.behavior(b->id);
            fill(b->outputs, b->entry->outputs);
            fill(b->links, b->entry->links);
            fill(b->children, b->entry->children);
        } else if (IoRecord* io = find<IoRecord>(e)) {
            const program::Io& entry = *m.io(m.as_io(e));
            io->input =
                (entry.object_flags & program::object_flags::IoTypeMask) == program::object_flags::IoIn;
            io->owner = find<BehaviorRecord>(entry.owner);
            fill(io->links, entry.links);
        } else if (LinkRecord* l = find<LinkRecord>(e)) {
            l->id = m.as_link(e);
            const program::Link& entry = *m.link(l->id);
            l->initial_delay = entry.initial_delay;
            l->start = find<IoRecord>(entry.start);
            l->end = find<IoRecord>(entry.end);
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
    if (saved.slots_.size() != slots_.size() || saved.roots_ != roots_)
        return false;
    for (std::size_t i = 0; i < slots_.size(); ++i)
        if (!slots_[i].same_entry(saved.slots_[i]))
            return false;
    if (!world_.restore(saved.world_))
        return false;
    for (std::size_t i = 0; i < slots_.size(); ++i)
        visit(*this, slots_[i], [&](auto&, auto* to) {
            put_state(*to, *static_cast<decltype(to)>(saved.slots_[i].state));
        });
    return true;
}

std::optional<std::span<const std::uint8_t>> Store::value(program::ParamId id) const {
    const ParamState* s = param(id);
    if (!s)
        return std::nullopt;
    return std::span<const std::uint8_t>(s->value);
}

std::span<std::uint8_t> Store::value_mut(program::ParamId id) {
    ParamState* s = find<ParamState>(id);
    if (!s)
        return {};
    return std::span<std::uint8_t>(s->value);
}

bool Store::set_value_raw(program::ParamId id, std::span<const std::uint8_t> bytes) {
    ParamState* s = find<ParamState>(id);
    if (!s)
        return false;
    assign_value(s->value, bytes);
    return true;
}

void Store::clear_in_delayed_list(program::LinkId link) {
    if (LinkState* s = this->link(link))
        s->old_flags &= ~link_old_flags::InDelayedList;
}

void Store::remove_delayed(program::BehaviorId graph, program::LinkId link) {
    BehaviorState* s = behavior(graph);
    if (!s)
        return;
    std::vector<program::LinkId>& delayed = s->delayed;
    if (const auto it = std::find(delayed.begin(), delayed.end(), link); it != delayed.end())
        delayed.erase(it);
}

void Store::reset_value(program::ParamId p, std::span<const std::uint8_t> bytes) {
    if (ParamState* s = find<ParamState>(p))
        assign_value(s->value, bytes);
}

void Store::write_myself(const Module& m, program::ParamId local) {
    ParamState* s = find<ParamState>(local);
    const program::Param* p = m.param(local);
    if (s && p)
        put_myself_id(m, *p, s->value);
}

}  // namespace reck2::state
