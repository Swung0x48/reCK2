#include "reck2/own/snapshot.hpp"

#include <algorithm>
#include <cstring>
#include <iterator>
#include <numeric>
#include <span>

namespace reck2::own {

using program::Kind;
using program::ParamId;
using program::Ref;

namespace {

// Most void buffers can contain addresses. These locals store only values and CK object IDs.
bool plain_buffer(const program::Module& m, ParamId id) {
    const auto* p = m.param(id);
    if (!p || p->type != program::Guid{0x4d082c90, 0x0c8339a2}) // CKPGUID_VOIDBUF
        return false;
    const auto* block = m.behavior(m.as_behavior(p->owner));
    const auto* proto = block ? m.prototype(block->prototype) : nullptr;
    if (!proto)
        return false;
    if (proto->guid == program::Guid{0x7f0517c2, 0x52cc76bb}) // TT Simple Shadow
        return !block->local_params.empty() && block->local_params[0] == id;
    if (proto->guid == program::Guid{0x36106bd9, 0x51813906}) // TT Extra
        return block->local_params.size() > 1 && block->local_params[1] == id;
    return false;
}

const std::byte* bytes_of(const void* p) {
    return static_cast<const std::byte*>(p);
}

// Where the state of an entry is now; empty: it has none.
std::span<const std::byte> state_of(const Nodes& nodes, Ref entry, Kind kind) {
    switch (kind) {
    case Kind::Behavior:
        if (const NodeRecord* const r = nodes.node({entry.index, entry.generation}))
            return {bytes_of(r), NodeRecord::bytes(r->shape)};
        break;
    case Kind::Io:
        if (const Port* const p = nodes.find(program::IoId{entry.index, entry.generation}); p && p->alone)
            return {bytes_of(p->word), sizeof(*p->word)};
        break;
    case Kind::Link:
        if (const Arc* const a = nodes.find(program::LinkId{entry.index, entry.generation}); a && a->alone)
            return {bytes_of(a->down), sizeof(*a->down)};
        break;
    case Kind::ParamIn:
        if (const std::uint32_t* const bits = nodes.bits({entry.index, entry.generation}))
            return {bytes_of(bits), sizeof(*bits)};
        break;
    case Kind::Param:
    case Kind::Operation:
    case Kind::Prototype: break;
    }
    return {};
}

std::uint32_t object_of(const program::Module& m, Ref e, Kind kind) {
    switch (kind) {
    case Kind::Behavior: return m.behavior(m.as_behavior(e))->object_id;
    case Kind::Io: return m.io(m.as_io(e))->object_id;
    case Kind::Link: return m.link(m.as_link(e))->object_id;
    case Kind::ParamIn: return m.param_in(m.as_param_in(e))->object_id;
    default: return m.param(m.as_param(e))->object_id;
    }
}

// The heaps, as Nodes::saved() has them.
constexpr std::size_t Records = 0, Fixed = 1, Strings = 2, Values = 3;

}  // namespace

// ---- what a snapshot has of an entry

ParamValue ScriptSnapshot::value(const Item& item) const {
    ParamValue v;
    copies_[Values].read(*nodes_->saved()[Values], item.at, 0, &v, sizeof v);
    return v;
}

void ScriptSnapshot::read(const Item& item, std::vector<std::uint8_t>& to) const {
    if (item.kind != Kind::Param) {
        to.resize(item.bytes);
        return copies_[Records].read(*nodes_->saved()[Records], item.at, 0, to.data(), to.size());
    }
    const ParamValue v = value(item);
    to.resize(static_cast<std::size_t>(v.size));
    const std::size_t heap = v.kind() == ValueKind::Fixed ? Fixed : Strings;
    if (v.size != 0)
        copies_[heap].read(*nodes_->saved()[heap], v.at, 0, to.data(), to.size());
}

std::size_t ScriptSnapshot::bytes() const {
    return copies_[Records].bytes() + copies_[Fixed].bytes() + copies_[Strings].bytes();  // not where the values lie
}

std::string text(const program::Module& m, const Difference& d) {
    static constexpr const char* What[] = {"the script", "the state of the", ""};
    static constexpr const char* Kinds[] = {"behavior", "port", "link", "input parameter", "parameter", "operation",
                                            "prototype"};
    const program::Behavior* const b = m.behavior(m.as_behavior(d.entry));
    const program::Param* const p = m.param(m.as_param(d.entry));
    const program::Name* const name = b ? &b->name : p ? &p->name : nullptr;
    std::string s = What[static_cast<int>(d.what)];
    if (d.what != Difference::What::Script)
        s += (s.empty() ? "" : " ") + std::string(Kinds[static_cast<int>(d.kind)]);
    s += " " + std::to_string(d.object);
    if (name && *name)
        s += " (" + std::string(**name) + ")";
    switch (d.what) {
    case Difference::What::Script: return s + " is another one or was edited";
    case Difference::What::Gone: return s + " is not on both sides, or of another size";
    case Difference::What::State: break;
    }
    return s + " differs from byte " + std::to_string(d.byte);
}

ScriptSnapshots::ScriptSnapshots(Scripts& scripts, Indirect indirect)
    : m_(scripts.module), nodes_(scripts.nodes), indirect_(std::move(indirect)) {
    const auto cells = std::make_shared<state::Cells>();
    for (const state::Heap* const heap : nodes_.saved())
        copies_.emplace_back(*heap, cells);
}

// ---- which entry has its state where

// Some that are no addresses by their type's word hold one all the same, and the other way round. Gives whether a value
// found its place just now.
bool ScriptSnapshots::kind_changes(ParamId id) {
    const ParamValue& v = *nodes_.value(id);
    const bool address = v.kind() == ValueKind::Address ? !plain_buffer(m_, id) : indirect_ && indirect_(id);
    if (address == (v.kind() == ValueKind::Address))
        return false;
    nodes_.settle(id, address ? ValueKind::Address : ValueKind::Sized);
    return true;
}

const std::shared_ptr<const ScriptSnapshot::Loose>& ScriptSnapshots::layout() {
    if (current())
        return loose_;
    const bool scripts_stay = loose_ && fits(*loose_->inside);
    bool changed = false;
    if (const auto changes = scripts_stay ? nodes_.value_changes(loose_->value_changes) : std::nullopt) {
        const std::vector<ParamId> ids(changes->begin(), changes->end());
        // The next layout asks for a loose one again anyway.
        for (const ParamId id : ids)
            changed |= nodes_.has(id) && kind_changes(id) && m_.param(id)->owner;
    } else {
        nodes_.each_value([&](ParamId id) { changed |= kind_changes(id); });
    }
    return loose_ = scripts_stay && !changed ? next_layout() : new_layout();
}

void ScriptSnapshots::add_item(std::vector<Item>& items, std::vector<ParamId>& addresses, Ref e, Kind kind) const {
    if (const ParamValue* const v = nodes_.value(m_.as_param(e))) {
        if (v->kind() == ValueKind::Address)
            addresses.push_back(m_.as_param(e));
        else
            items.push_back({e, kind, object_of(m_, e, kind), m_.param(m_.as_param(e))->type, bytes_of(v), 0});
    } else if (const std::span<const std::byte> state = state_of(nodes_, e, kind); !state.empty()) {
        items.push_back({e, kind, object_of(m_, e, kind), {}, state.data(), static_cast<std::uint32_t>(state.size())});
    }
}

std::shared_ptr<const ScriptSnapshot::Loose> ScriptSnapshots::new_layout() const {
    auto inside = std::make_shared<Inside>();
    auto loose = std::make_shared<Loose>();
    std::vector<ParamId> loose_addresses;
    for (std::uint32_t i = 0; i < m_.entry_count(); ++i) {
        const Ref e = m_.entry(i);
        const Kind kind = m_.kind(e).value_or(Kind::Prototype);
        if (kind == Kind::Behavior && !m_.behavior(m_.as_behavior(e))->parent)
            inside->roots.push_back({m_.as_behavior(e), m_.behavior(m_.as_behavior(e))->structure_version});
        const bool outside = kind == Kind::Param && !m_.param(m_.as_param(e))->owner;
        add_item(outside ? loose->items : inside->items, outside ? loose_addresses : inside->addresses, e, kind);
    }
    for (std::uint32_t i = 0; i < inside->items.size(); ++i)
        if (const ParamValue* const v = nodes_.value(m_.as_param(inside->items[i].entry)); v && v->kind() == ValueKind::Sized)
            inside->sized.push_back(i);
    std::ranges::sort(inside->sized, std::less<>(), [&](std::uint32_t i) { return inside->items[i].at; });
    inside->edits = m_.edits();
    inside->script_places = nodes_.script_places();
    loose->addresses = inside->addresses;
    loose->addresses.insert(loose->addresses.end(), loose_addresses.begin(), loose_addresses.end());
    loose->places = nodes_.places();
    loose->value_changes = nodes_.value_changes();
    loose->inside = std::move(inside);
    return loose;
}

std::shared_ptr<const ScriptSnapshot::Loose> ScriptSnapshots::next_layout() const {
    const Loose& last = *loose_;
    const std::ptrdiff_t of_scripts = std::ssize(last.inside->addresses);
    std::vector<ParamId> changed;
    if (const auto changes = nodes_.value_changes(last.value_changes)) {
        changed.assign(changes->begin(), changes->end());
    } else {  // every one may have
        for (const Item& item : last.items)
            changed.push_back({item.entry.index, item.entry.generation});
        changed.insert(changed.end(), last.addresses.begin() + of_scripts, last.addresses.end());
        nodes_.each_value([&](ParamId id) {
            if (const program::Param* const p = m_.param(id); p && !p->owner)
                changed.push_back(id);
        });
    }
    const auto order = [](Ref id) { return std::pair(id.index, id.generation); };
    std::ranges::sort(changed, {}, order);
    const auto twice = std::ranges::unique(changed);
    changed.erase(twice.begin(), twice.end());
    const auto stays = [&](Ref e) { return !std::ranges::binary_search(changed, order(e), {}, order); };

    auto made = std::make_shared<Loose>();
    made->inside = last.inside;
    made->places = nodes_.places();
    made->value_changes = nodes_.value_changes();
    std::vector<Item> fresh;
    std::vector<ParamId> fresh_addresses;
    for (const ParamId id : changed)
        if (const program::Param* const p = m_.param(id); p && !p->owner && nodes_.has(id))
            add_item(fresh, fresh_addresses, id, Kind::Param);
    made->items.reserve(last.items.size() + fresh.size());
    std::ranges::copy_if(last.items, std::back_inserter(made->items), stays, &Item::entry);
    const auto middle = std::ssize(made->items);
    made->items.insert(made->items.end(), fresh.begin(), fresh.end());
    std::ranges::inplace_merge(made->items, made->items.begin() + middle, {}, [](const Item& item) { return item.entry.index; });
    made->addresses.assign(last.addresses.begin(), last.addresses.begin() + of_scripts);
    std::copy_if(last.addresses.begin() + of_scripts, last.addresses.end(), std::back_inserter(made->addresses), stays);
    const auto fresh_ones = std::ssize(made->addresses);
    made->addresses.insert(made->addresses.end(), fresh_addresses.begin(), fresh_addresses.end());
    std::ranges::inplace_merge(made->addresses.begin() + of_scripts, made->addresses.begin() + fresh_ones, made->addresses.end(), {},
                               &ParamId::index);
    return made;
}

// ---- taking one

void ScriptSnapshots::take(ScriptSnapshot& into) {
    into.loose_ = layout();
    into.inside_ = into.loose_->inside;
    into.nodes_ = &nodes_;
    const bool known = marks_hold();
    look_at_all();  // until this is done: a copy can run out of memory on the way
    for (std::size_t i = 0; i < copies_.size(); ++i) {
        copies_[i].take(known);
        into.copies_[i] = copies_[i].last();
    }
    marked_since_ = nodes_.clear();
}

std::optional<std::string> ScriptSnapshots::unmarked() {
    nodes_.leave_out_reach();
    if (!marks_hold())
        return {};
    for (const state::Copies& c : copies_) {
        const std::byte* const at = c.unmarked();
        if (!at)
            continue;
        const auto lies_in = [at](const void* first, std::size_t bytes) {
            const std::less<> before;
            return !before(at, bytes_of(first)) && before(at, bytes_of(first) + bytes);
        };
        const std::shared_ptr<const Loose>& now = layout();
        for (const std::vector<Item>* const items : {&now->inside->items, &now->items})
            for (const Item& item : *items) {
                const ParamValue* const v = nodes_.value(m_.as_param(item.entry));
                const void* const first = v && lies_in(v->at, static_cast<std::size_t>(v->size)) ? static_cast<const void*>(v->at) : item.at;
                const std::size_t bytes = !v ? item.bytes : first == item.at ? sizeof *v : static_cast<std::size_t>(v->size);
                if (lies_in(first, bytes))
                    return text(m_, {Difference::What::State, item.entry, item.kind, item.object,
                                     static_cast<std::uint32_t>(at - bytes_of(first))}) + (v && first == item.at ? " of where it lies" : "");
            }
        return "the memory of the scripts differs where no entry has its state";
    }
    return {};
}

// ---- putting one back

std::optional<Difference> ScriptSnapshots::check(const ScriptSnapshot& from) {
    if (fits(*from.inside_)) return {};
    // Checking structure needs only the roots. Build a full map on the next capture.
    const bool mapped = loose_ && fits(*loose_->inside);
    if (!mapped && (edits_ != m_.edits() || script_places_ != nodes_.script_places())) {
        roots_.clear();
        m_.each_root([&](program::BehaviorId id, const program::Behavior& b) {
            roots_.push_back({id, b.structure_version});
        });
        edits_ = m_.edits();
        script_places_ = nodes_.script_places();
    }
    const auto& roots = mapped ? loose_->inside->roots : roots_;
    const auto& theirs = from.inside_->roots;
    const auto [then, today] = std::ranges::mismatch(theirs, roots);
    if (then == theirs.end() && today == roots.end()) return {};
    const ScriptSnapshot::Root& root = then != theirs.end() ? *then : *today;
    const program::Behavior* const b = m_.behavior(root.id);
    return Difference{Difference::What::Script, root.id, Kind::Behavior, b ? b->object_id : 0};
}

std::optional<Difference> ScriptSnapshots::check_values(const ScriptSnapshot& from, const FindValue& find,
                                                         std::span<const std::uint32_t> creating) {
    if (!fits(*from.inside_))
        for (const Item& item : from.inside_->items)
            if (auto d = match(item, find, creating, nullptr)) return d;
    for (const std::uint32_t n : away(from.loose_))
        if (auto d = match(from.loose_->items[n], find, creating, nullptr)) return d;
    return {};
}

const std::vector<std::uint32_t>& ScriptSnapshots::away(const std::shared_ptr<const Loose>& from) {
    auto& [of, since, list, others] = away_;
    if (of != from) {
        list.clear();
        others.clear();
        since = from->value_changes;
        of = from;
    }
    const auto changes = fits(*from->inside) ? nodes_.value_changes(since) : std::nullopt;
    if (!changes) {
        list.resize(from->items.size());
        std::iota(list.begin(), list.end(), 0u);
        others.clear();
        nodes_.each_value([&](ParamId id) { others.push_back(id); });
    } else if (!changes->empty()) {
        for (const ParamId id : *changes)
            if (const auto at = std::ranges::lower_bound(from->items, id.index, {}, [](const Item& item) { return item.entry.index; });
                at != from->items.end() && at->entry == id)
                list.push_back(static_cast<std::uint32_t>(at - from->items.begin()));
            else
                others.push_back(id);
        std::ranges::sort(list);
        const auto twice = std::ranges::unique(list);
        list.erase(twice.begin(), twice.end());
    }
    since = nodes_.value_changes();
    return list;
}

bool ScriptSnapshots::has_others(std::span<const Ref> found) {
    std::erase_if(away_.others, [&](ParamId id) {
        const ParamValue* const v = nodes_.value(id);
        const program::Param* const p = m_.param(id);
        return !v || v->kind() == ValueKind::Address || !p || p->owner;
    });
    return std::ranges::any_of(away_.others, [&](ParamId id) {
        const auto& items = away_.from->items;
        const auto at = std::ranges::lower_bound(items, id.index, {}, [](const Item& item) { return item.entry.index; });
        return (at == items.end() || at->entry != id) && std::ranges::find(found, id) == found.end();
    });
}

std::optional<Difference> ScriptSnapshots::match(const Item& item, const FindValue& find, std::span<const std::uint32_t> creating,
                                                 std::vector<Ref>* to) const {
    const auto missing = [&] { return Difference{Difference::What::Gone, item.entry, item.kind, item.object}; };
    Ref e = item.entry;
    if (item.kind == Kind::Param) {
        if (!nodes_.has(e)) {
            if (std::ranges::find(creating, item.object) != creating.end()) return {};
            if (find) e = find(item.object);
        }
        const program::Param* const p = m_.param(m_.as_param(e));
        const ParamValue* const v = nodes_.value(m_.as_param(e));
        if (!p || p->type != item.type || !v || (v->kind() == ValueKind::Address && !plain_buffer(m_, m_.as_param(e)))) return missing();
    } else if (state_of(nodes_, e, item.kind).size() != item.bytes) {
        return missing();
    }
    if (to) to->push_back(e);
    return {};
}

void ScriptSnapshots::put_item(const ScriptSnapshot& from, const Item& item, Ref to, std::vector<std::uint8_t>& bytes) {
    from.read(item, bytes);
    if (item.kind == Kind::Param) {
        const ParamId id = m_.as_param(to);
        nodes_.assign(id, bytes);
        nodes_.value(id)->set_bits(from.value(item).bits());
    } else {
        const std::span<const std::byte> state = state_of(nodes_, to, item.kind);
        // There are thousands of input parameters, and hardly one was enabled or disabled since.
        if (item.kind != Kind::ParamIn || std::memcmp(state.data(), bytes.data(), bytes.size()) != 0)
            state::write(state.data(), bytes.data(), bytes.size());
    }
}

// `found`: who has the values of away() now.
void ScriptSnapshots::put_whole(const ScriptSnapshot& from, std::span<const Ref> found) {
    const bool known = marks_hold();
    look_at_all();  // until this is done
    struct Was {
        const Item* item;
        const std::uint8_t* at;
        std::int32_t size;
    };
    std::vector<Was> sized;
    const std::less<> before;
    const auto note = [&](const std::byte* block) {
        const std::vector<Item>& items = from.inside_->items;
        const std::vector<std::uint32_t>& list = from.inside_->sized;
        // One that begins in the small block: a ParamValue fits into one.
        auto n = std::ranges::lower_bound(list, block, before, [&](std::uint32_t i) { return items[i].at; });
        for (; n != list.end() && before(items[*n].at, block + state::SmallBlock); ++n) {
            const auto& v = *reinterpret_cast<const ParamValue*>(items[*n].at);
            sized.push_back({&items[*n], v.at, v.size});
        }
    };
    for (std::size_t i = 0; i < copies_.size(); ++i) {
        if (i == Values)
            copies_[i].put_back(from.copies_[i], known, note);
        else
            copies_[i].put_back(from.copies_[i], known, [](const std::byte*) {});
    }
    marked_since_ = nodes_.clear();

    for (std::size_t i = 0; i < found.size(); ++i) {
        const ParamId id = m_.as_param(found[i]);
        const auto& value = *reinterpret_cast<const ParamValue*>(from.loose_->items[away_.list[i]].at);
        if (nodes_.value(id) != &value) {
            nodes_.place(id, value);
            nodes_.retyped(id);  // the layouts that know it know it elsewhere
        }
    }
    std::vector<ParamId> moved;
    for (const Was& w : sized)
        if (const auto& v = *reinterpret_cast<const ParamValue*>(w.item->at); v.at != w.at || v.size != w.size)
            moved.push_back(m_.as_param(w.item->entry));
    if (!moved.empty())
        nodes_.moved(moved);
}

std::optional<Difference> ScriptSnapshots::put_back(const ScriptSnapshot& from, const FindValue& find) {
    if (const std::optional<Difference> d = check(from))
        return d;
    // First all places, then the first write.
    const bool fit = fits(*from.inside_);
    std::vector<Ref> scripts, loose;
    if (!fit)
        for (const Item& item : from.inside_->items)
            if (auto d = match(item, find, {}, &scripts)) return d;
    const std::vector<std::uint32_t>& away = this->away(from.loose_);
    for (const std::uint32_t n : away)
        if (auto d = match(from.loose_->items[n], find, {}, &loose)) return d;
    if (fit && !has_others(loose)) {
        put_whole(from, loose);
    } else {
        look_at_all();
        std::vector<std::uint8_t> bytes;
        for (const Item& item : from.inside_->items)
            put_item(from, item, fit ? item.entry : scripts[static_cast<std::size_t>(&item - from.inside_->items.data())], bytes);
        auto next = away.begin();
        for (std::uint32_t n = 0; n < from.loose_->items.size(); ++n) {
            const bool is_away = next != away.end() && *next == n;
            put_item(from, from.loose_->items[n], is_away ? loose[static_cast<std::size_t>(next++ - away.begin())] : from.loose_->items[n].entry, bytes);
        }
    }
    nodes_.rebuild_indexes();
    return {};
}

std::optional<Difference> ScriptSnapshots::compare(const ScriptSnapshot& a, const ScriptSnapshot& b) {
    bool same = a.loose_ == b.loose_;
    for (std::size_t i = 0; i < a.copies_.size(); ++i)
        same = same && a.copies_[i].shares(b.copies_[i]);
    if (same)
        return {};
    const auto& roots_a = a.inside_->roots;
    const auto& roots_b = b.inside_->roots;
    const auto [ra, rb] = std::ranges::mismatch(roots_a, roots_b);
    if (ra != roots_a.end() || rb != roots_b.end())
        return Difference{Difference::What::Script, ra != roots_a.end() ? ra->id : rb->id, Kind::Behavior, 0};
    std::vector<std::uint8_t> bytes_a, bytes_b;
    // Both lists go by entry number. A value made again with its old CK_ID has another entry: such are paired after.
    const auto part = [&](const Item& x, const Item& y) -> std::optional<Difference> {
        a.read(x, bytes_a);
        b.read(y, bytes_b);
        const auto [da, db] = std::ranges::mismatch(bytes_a, bytes_b);
        if (da == bytes_a.end() && db == bytes_b.end() && (x.kind != Kind::Param || a.value(x).bits() == b.value(y).bits()))
            return {};
        return Difference{bytes_a.size() == bytes_b.size() || x.kind == Kind::Param ? Difference::What::State : Difference::What::Gone,
                          x.entry, x.kind, x.object, static_cast<std::uint32_t>(da - bytes_a.begin())};
    };
    const auto all = [](const ScriptSnapshot& s) {
        std::vector<Item> list(s.inside_->items);
        list.insert(list.end(), s.loose_->items.begin(), s.loose_->items.end());
        std::ranges::inplace_merge(list, list.begin() + std::ssize(s.inside_->items), {}, [](const Item& x) { return x.entry.index; });
        return list;
    };
    const auto items_a = all(a), items_b = all(b);
    std::vector<Item> only_a, only_b;
    auto ia = items_a.begin();
    auto ib = items_b.begin();
    while (ia != items_a.end() || ib != items_b.end()) {
        if (ib == items_b.end() || (ia != items_a.end() && ia->entry.index < ib->entry.index)) {
            only_a.push_back(*ia++);
        } else if (ia == items_a.end() || ia->entry.index > ib->entry.index) {
            only_b.push_back(*ib++);
        } else if (ia->entry != ib->entry) {
            only_a.push_back(*ia++);
            only_b.push_back(*ib++);
        } else if (const auto d = part(*ia++, *ib++)) {
            return d;
        }
    }
    const auto object = [](const Item& x) { return x.object; };
    std::ranges::sort(only_a, {}, object);
    std::ranges::sort(only_b, {}, object);
    for (std::size_t i = 0; i < only_a.size() || i < only_b.size(); ++i) {
        const Item* const x = i < only_a.size() ? &only_a[i] : nullptr;
        const Item* const y = i < only_b.size() ? &only_b[i] : nullptr;
        if (!x || !y || x->object != y->object || x->kind != Kind::Param || y->kind != Kind::Param || x->type != y->type) {
            const Item& alone = !y || (x && x->object < y->object) ? *x : *y;
            return Difference{Difference::What::Gone, alone.entry, alone.kind, alone.object};
        }
        if (const auto d = part(only_a[i], only_b[i]))
            return d;
    }
    return {};
}

}  // namespace reck2::own
