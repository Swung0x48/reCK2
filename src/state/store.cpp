#include "reck2/state/store.hpp"

#include <algorithm>
#include <cstddef>
#include <functional>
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

void put_myself_id(const Module& m, const program::Param& p, std::span<std::uint8_t> value) {
    if (value.size() < 4)
        return;
    const std::uint32_t object = myself_id(m, p);
    for (std::size_t i = 0; i < 4; ++i)
        value[i] = static_cast<std::uint8_t>(object >> (8 * i));
}

// The state of one record into another; its program part stays.
void put_state(BehaviorRecord& to, const BehaviorRecord& from) {
    static_cast<BehaviorState&>(to) = from;
    to.flags() = from.flags();
}
void put_state(IoRecord& to, const IoRecord& from) { *to.port = *from.port; }
void put_state(LinkRecord& to, const LinkRecord& from) { to = from.state(); }
void put_state(OperationState& to, const OperationState& from) { to = from; }

bool same_state(const BehaviorRecord& a, const BehaviorRecord& b) {
    return static_cast<const BehaviorState&>(a) == b && a.flags() == b.flags();
}
bool same_state(const IoRecord& a, const IoRecord& b) { return *a.port == *b.port; }
bool same_state(const LinkRecord& a, const LinkRecord& b) { return a.state() == b.state(); }
bool same_state(const OperationState& a, const OperationState& b) { return a == b; }

// Calls `value` with every output, local or operation output parameter, `bits` with every input parameter.
template <typename Slots, typename Value, typename Bits>
void each_param(const Slots& slots, const Value& value, const Bits& bits) {
    for (std::uint32_t i = 0; i < slots.size(); ++i) {
        if (slots[i].kind == Kind::Param)
            value(program::ParamId{i, slots[i].generation});
        else if (slots[i].kind == Kind::ParamIn)
            bits(program::ParamInId{i, slots[i].generation});
    }
}

// Writes a field of a record's program part; whether it held another value.
template <typename T>
bool put(T& field, T value) {
    if (field == value)
        return false;
    field = value;
    return true;
}

// CKBehavior::Execute looks at USEFUNCTION first, then for graph data.
Runs runs_as(const program::Behavior& b) {
    if ((b.flags & program::behavior_flags::UseFunction) != 0)
        return Runs::Block;
    return b.kind == program::BehaviorKind::Graph ? Runs::Graph : Runs::Nothing;
}

}  // namespace

template <typename Self, typename F>
void Store::visit(Self& self, const Slot& s, F&& f) {
    switch (s.kind) {
    case Kind::Behavior: f(self.behaviors_, static_cast<BehaviorRecord*>(s.state)); break;
    case Kind::Io: f(self.ios_, static_cast<IoRecord*>(s.state)); break;
    case Kind::Link: f(self.links_, static_cast<LinkRecord*>(s.state)); break;
    case Kind::Operation: f(self.operations_, static_cast<OperationState*>(s.state)); break;
    case Kind::ParamIn:
    case Kind::Param:
    case Kind::Prototype: break;  // no record
    }
}

Store::Store(const Store& o)
    : own_(std::make_unique<own::Nodes>(*o.nodes_)), nodes_(own_.get()), slots_(o.slots_), roots_(o.roots_),
      world_(o.world_) {
    o.look(nullptr);
    for (std::uint32_t i = 0; i < slots_.size(); ++i) {
        Slot& s = slots_[i];
        visit(*this, s, [&](auto& pool, const auto* from) {
            auto* to = pool.add({});
            s.state = to;
            find_state(s, {i, s.generation});
            put_state(*to, *from);
        });
    }
}

void Store::find_state(const Slot& s, program::Ref entry) {
    if (s.kind == Kind::Behavior)
        static_cast<BehaviorRecord*>(s.state)->node = nodes_->node({entry.index, entry.generation});
    else if (s.kind == Kind::Io)
        static_cast<IoRecord*>(s.state)->port = nodes_->port({entry.index, entry.generation});
    else if (s.kind == Kind::Link)
        static_cast<LinkRecord*>(s.state)->down = nodes_->countdown({entry.index, entry.generation});
}

bool Store::operator==(const Store& o) const {
    if (slots_.size() != o.slots_.size() || roots_ != o.roots_ || !(world_ == o.world_))
        return false;
    look(nullptr);
    o.look(nullptr);
    bool same = true;
    for (std::size_t i = 0; same && i < slots_.size(); ++i) {
        same = slots_[i].same_entry(o.slots_[i]);
        if (same)
            visit(*this, slots_[i], [&](const auto&, const auto* a) {
                same = same_state(*a, *static_cast<decltype(a)>(o.slots_[i].state));
            });
    }
    if (!same)
        return false;
    each_param(
        slots_,
        [&](program::ParamId p) {
            const own::ParamValue &a = *nodes_->value(p), &b = *o.nodes_->value(p);
            same = same && a.bits == b.bits && std::ranges::equal(a.bytes(), b.bytes());
        },
        [&](program::ParamInId in) { same = same && *nodes_->bits(in) == *o.nodes_->bits(in); });
    return same;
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
    look(nullptr);  // while every record is still where it was
    std::vector<const void*> changed;
    for (const program::Ref e : nodes_->level(m)) {
        const program::Param* p = m.param(m.as_param(e));
        if (!p)
            continue;
        own::ParamValue& value = *nodes_->value(m.as_param(e));
        if (init)
            value.assign(init(m.as_param(e), *p).bytes);
        if (p->cls == program::ParamClass::Local && (p->object_flags & program::object_flags::ParamThis))
            put_myself_id(m, *p, value.bytes());
    }
    slots_.resize(m.entry_count());
    for (std::uint32_t i = 0; i < m.entry_count(); ++i) {
        const program::Ref e = m.entry(i);
        const Kind kind = m.kind(e).value_or(Kind::Prototype);
        Slot& s = slots_[i];
        const std::uint32_t generation = kind == Kind::Prototype ? 0 : e.generation;
        if (s.generation == generation)
            continue;
        visit(*this, s, [&](auto& pool, auto* state) {  // freed: its state goes with it
            pool.remove(state);
            if constexpr (std::is_same_v<decltype(state), BehaviorRecord*>)
                state->node = &gone_;
            changed.push_back(state);
        });
        s = {generation == 0 ? Kind::Prototype : kind, generation, nullptr};
        visit(*this, s, [&s](auto& pool, auto* none) { s.state = pool.add(std::remove_pointer_t<decltype(none)>{}); });
    }

    fill_records(m, changed);
    std::erase_if(roots_, [&m](program::BehaviorId r) { return !m.behavior(r); });
    if (!listener_ || changed.empty())
        return;
    std::sort(changed.begin(), changed.end(), std::less<>());
    changed.erase(std::unique(changed.begin(), changed.end()), changed.end());
    listener_->changed(changed);
}

// Whether the list was another one.
template <typename R, typename Id>
bool Store::fill(std::vector<R*>& records, const std::vector<Id>& ids) {
    bool other = false;
    std::size_t n = 0;
    for (const Id id : ids) {
        R* const r = find<R>(id);
        if (!r)
            continue;
        if (n == records.size())
            records.push_back(nullptr);
        other |= put(records[n++], r);
    }
    other |= n != records.size();
    records.resize(n);
    return other;
}

// Every record, not only the new ones: an edit changes the lists and ends of
// entries that stay. A record whose program part changes goes into `changed`.
void Store::fill_records(const Module& m, std::vector<const void*>& changed) {
    for (std::uint32_t i = 0; i < slots_.size(); ++i) {
        const program::Ref e = m.entry(i);
        find_state(slots_[i], e);
        bool other = false;
        if (BehaviorRecord* b = find<BehaviorRecord>(e)) {
            const program::Behavior& entry = *m.behavior(m.as_behavior(e));
            const Runs runs = runs_as(entry);
            other |= put(b->id, m.as_behavior(e));
            other |= put(b->runs, runs);
            other |= put(b->priority, entry.priority);
            other |= put(b->function, entry.kind == program::BehaviorKind::Function && runs == Runs::Block
                                          ? entry.function
                                          : program::Kernel{});
            other |= fill(b->outputs, entry.outputs);
            other |= fill(b->links, entry.links);
            other |= fill(b->children, entry.children);
        } else if (IoRecord* io = find<IoRecord>(e)) {
            const program::Io& entry = *m.io(m.as_io(e));
            other |= put(io->input,
                         (entry.object_flags & program::object_flags::IoTypeMask) == program::object_flags::IoIn);
            other |= put(io->owner, find<BehaviorRecord>(entry.owner));
            other |= fill(io->links, entry.links);
        } else if (LinkRecord* l = find<LinkRecord>(e)) {
            const program::Link& entry = *m.link(m.as_link(e));
            other |= put(l->id, m.as_link(e));
            other |= put(l->initial_delay, entry.initial_delay);
            other |= put(l->start, find<IoRecord>(entry.start));
            other |= put(l->end, find<IoRecord>(entry.end));
        }
        if (other)
            changed.push_back(slots_[i].state);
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
    if (listener_)
        listener_->added(root);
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
    touch(nullptr, nullptr);
    for (std::size_t i = 0; i < slots_.size(); ++i)
        visit(*this, slots_[i], [&](auto&, auto* to) {
            put_state(*to, *static_cast<decltype(to)>(saved.slots_[i].state));
        });
    each_param(
        slots_,
        [&](program::ParamId p) {
            const own::ParamValue& from = *saved.nodes_->value(p);
            nodes_->value(p)->assign(from.bytes());
            nodes_->value(p)->bits = from.bits;
        },
        [&](program::ParamInId in) { *nodes_->bits(in) = *saved.nodes_->bits(in); });
    return true;
}

std::optional<std::span<const std::uint8_t>> Store::value(program::ParamId id) const {
    const own::ParamValue* s = param(id);
    return s ? std::optional<std::span<const std::uint8_t>>(s->bytes()) : std::nullopt;
}

std::span<std::uint8_t> Store::value_mut(program::ParamId id) {
    const own::ParamValue* s = param(id);
    return s ? s->bytes() : std::span<std::uint8_t>{};
}

bool Store::set_value_raw(program::ParamId id, std::span<const std::uint8_t> bytes) {
    own::ParamValue* s = nodes_->value(id);
    if (!s)
        return false;
    s->assign(bytes);
    return true;
}

void Store::modify_flags(program::BehaviorId b, std::uint32_t add, std::uint32_t remove) {
    BehaviorRecord* s = behavior(b);
    if (!s)
        return;
    const auto modified = [&] { return ((s->flags() | add) & ~remove) & program::behavior_flags::StateMask; };
    if (((add | remove) & SchedulerFlags) != 0) {
        look(s);
        const std::uint32_t changed = (s->flags() ^ modified()) & SchedulerFlags;
        if (changed != 0)
            touch(s, (changed & program::behavior_flags::Reserved0) == 0 ? s : nullptr);
    }
    s->flags() = modified();
}

void Store::set_io(program::IoId io, std::uint32_t bits) {
    IoRecord* s = find<IoRecord>(io);
    if (!s)
        return;
    if (((*s->port ^ bits) & program::object_flags::IoActive) != 0)
        touch(s, s->owner);
    *s->port = bits;
}

void Store::set_link(program::LinkId link, const LinkState& state) {
    LinkRecord* s = this->link(link);
    if (!s)
        return;
    look(s);
    if (s->state() == state)
        return;
    touch(s, nullptr);
    *s = state;
}

void Store::set_lists(program::BehaviorId graph, std::vector<program::LinkId> delayed,
                      std::vector<program::BehaviorId> stack) {
    BehaviorRecord* s = behavior(graph);
    if (!s)
        return;
    look(s);
    if (s->delayed == delayed && s->stack == stack)
        return;
    touch(s, s);
    s->delayed = std::move(delayed);
    s->stack = std::move(stack);
}

void Store::clear_in_delayed_list(program::LinkId link) {
    const LinkRecord* s = this->link(link);
    if (!s)
        return;
    look(s);
    LinkState cleared = s->state();
    cleared.old_flags &= ~program::link_old_flags::InDelayedList;
    set_link(link, cleared);
}

void Store::remove_delayed(program::BehaviorId graph, program::LinkId link) {
    const BehaviorRecord* s = behavior(graph);
    if (!s)
        return;
    look(s);
    std::vector<program::LinkId> delayed = s->delayed;
    if (const auto it = std::find(delayed.begin(), delayed.end(), link); it != delayed.end()) {
        delayed.erase(it);
        set_lists(graph, std::move(delayed), s->stack);
    }
}

void Store::reset_value(program::ParamId p, std::span<const std::uint8_t> bytes) {
    set_value_raw(p, bytes);
}

void Store::write_myself(const Module& m, program::ParamId local) {
    if (const program::Param* p = m.param(local))
        put_myself_id(m, *p, value_mut(local));
}

}  // namespace reck2::state
