#include "reck2/own/snapshot.hpp"

#include <algorithm>
#include <bit>
#include <cstring>
#include <functional>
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

// What lies where the state of an entry is now, a value of its own size left out; empty: it has none.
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
    case Kind::Param:
        if (const ParamValue* const v = nodes.value({entry.index, entry.generation}); v && v->kind == ValueKind::Fixed)
            return {bytes_of(v->data()), static_cast<std::size_t>(v->size)};
        break;
    case Kind::ParamIn:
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
    default: return m.param(m.as_param(e))->object_id;
    }
}

}  // namespace

std::size_t ScriptSnapshot::bytes() const {
    std::size_t bytes = state_.size();
    for (const auto* const list : {&sized_, &loose_sized_})
        for (std::size_t i = 0; i < list->size(); ++i)
            bytes += (*list)[i].bytes.size() + sizeof(ValueGroup::ends);
    return bytes;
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

bool ScriptSnapshots::current(const Map& layout) const {
    return layout.edits == m_.edits() && layout.places == nodes_.places();
}

bool ScriptSnapshots::fits(const Map& layout) const {
    return layout.edits == m_.edits() && layout.script_places == nodes_.script_places();
}

const std::shared_ptr<const ScriptSnapshot::Map>& ScriptSnapshots::map() {
    if (!map_ || !current(*map_)) {
        auto made = map_ && fits(*map_) ? make_map_again() : nullptr;
        map_ = made ? std::move(made) : make_map();
    }
    return map_;
}

// False: a value of a fixed size that is an address, which nobody can leave out of a copy of its whole arena.
bool ScriptSnapshots::add_item(Map& map, std::vector<Item>& items, std::vector<ParamId>& addresses, Ref e, Kind kind) const {
    const ParamId id = m_.as_param(e);
    const ParamValue* const v = nodes_.value(id);
    const program::Guid type = v ? m_.param(id)->type : program::Guid{};
    const bool plain = v && v->kind == ValueKind::Address && plain_buffer(m_, id);
    if (v && !plain && (v->kind == ValueKind::Address || (indirect_ && indirect_(id)))) {
        addresses.push_back(id);
        return v->kind != ValueKind::Fixed;
    }
    if (v && (plain || v->kind == ValueKind::Sized)) {
        items.push_back({e, kind, object_of(m_, e, kind), type, nullptr, 0, 0});
        return true;
    }
    const std::span<const std::byte> state = state_of(nodes_, e, kind);
    if (state.empty())
        return true;
    items.push_back({e, kind, object_of(m_, e, kind), type, state.data(), 0, static_cast<std::uint32_t>(state.size())});
    if (v && (map.arenas.empty() || map.arenas.back() != v->arena) && std::ranges::find(map.arenas, v->arena) == map.arenas.end())
        map.arenas.push_back(v->arena);
    return true;
}

namespace {

// Numbers the values that have a size of their own.
template <typename Item, typename Sized>
void number(const Nodes& nodes, std::vector<Item>& items, Sized& sized) {
    for (Item& item : items) {
        if (item.at)
            continue;
        const ParamId id{item.entry.index, item.entry.generation};
        ParamValue* const v = nodes.value(id);
        item.offset = static_cast<std::uint32_t>(sized.values.size());
        sized.values.push_back(v);
        sized.ids.push_back(id);
        sized.marked.add(Marks::object_place(v), item.offset);
    }
    sized.marked.finish(Marks::ObjectWords);
}

}  // namespace

// The places in the copy of the pieces from number `first` on, and the marks of their grains.
void ScriptSnapshots::place(Map& map, std::size_t first) const {
    for (std::size_t n = first; n < map.pieces.size(); ++n) {
        ScriptSnapshot::Piece& piece = map.pieces[n];
        piece.offset = map.bytes;
        for (std::uint32_t at = 0; at < piece.bytes;) {
            const std::uint32_t in = map.bytes % SharedBytes::Grain;
            if (in == 0)
                map.first_piece.push_back(static_cast<std::uint32_t>(n));
            const auto k = std::min(piece.bytes - at, static_cast<std::uint32_t>(SharedBytes::Grain) - in);
            map.marked.add(piece.at + at, k, static_cast<std::uint32_t>(map.bytes / SharedBytes::Grain));
            at += k;
            map.bytes += k;
        }
    }
    map.marked.finish(Marks::Words);
}

std::shared_ptr<const ScriptSnapshot::Map> ScriptSnapshots::make_map() const {
    auto made = std::make_shared<Map>();
    auto inside = std::make_shared<ScriptSnapshot::Inside>();
    Map& map = *made;
    std::vector<ParamId> loose_addresses;
    for (std::uint32_t i = 0; i < m_.entry_count(); ++i) {
        const Ref e = m_.entry(i);
        const Kind kind = m_.kind(e).value_or(Kind::Prototype);
        if (kind == Kind::Behavior && !m_.behavior(m_.as_behavior(e))->parent)
            inside->roots.push_back({m_.as_behavior(e), m_.behavior(m_.as_behavior(e))->structure_version});
        const bool loose = kind == Kind::Param && !m_.param(m_.as_param(e))->owner;
        map.separate |= !add_item(map, loose ? map.loose : inside->items, loose ? loose_addresses : inside->addresses, e, kind);
    }
    map.addresses = inside->addresses;
    map.addresses.insert(map.addresses.end(), loose_addresses.begin(), loose_addresses.end());
    number(nodes_, inside->items, inside->sized);
    number(nodes_, map.loose, map.loose_sized);
    map.edits = m_.edits();
    map.places = nodes_.places();
    map.script_places = nodes_.script_places();
    map.value_changes = nodes_.value_changes();

    // A custom pointer subtype in a fixed arena precludes copying the whole arena. Build pieces only for the individual
    // plain values.
    if (map.separate) {
        for (std::vector<Item>* const list : {&inside->items, &map.loose})
            for (Item& item : *list)
                if (item.at) {
                    map.pieces.push_back({item.at, item.bytes, 0});
                    item.offset = static_cast<std::uint32_t>(map.pieces.size() - 1);
                }
        place(map, 0);
        for (std::vector<Item>* const list : {&inside->items, &map.loose})
            for (Item& item : *list)
                if (item.at)
                    item.offset = map.pieces[item.offset].offset;
        map.inside = std::move(inside);
        return made;
    }

    // The block of every record, the words that are alone, and the arenas' chunks. Once each, sorted by address, in which
    // order they are found again.
    const Block* block = nullptr;
    for (const Item& item : inside->items) {
        if (item.kind == Kind::Behavior) {
            const Block& of = nodes_.find(m_.as_behavior(item.entry))->memory;
            if (!block || *block != of)
                map.pieces.push_back({of.get(), static_cast<std::uint32_t>(block_bytes(of)), 0});
            block = &of;
        } else if (item.at && item.kind != Kind::Param) {
            map.pieces.push_back({item.at, item.bytes, 0});
        }
    }
    for (const auto& arena : map.arenas)
        arena->each_chunk([&](std::span<const std::byte> chunk) {
            if (!chunk.empty())
                map.pieces.push_back({chunk.data(), static_cast<std::uint32_t>(chunk.size()), 0});
        });
    std::ranges::sort(map.pieces, std::less<>(), &ScriptSnapshot::Piece::at);
    const auto twice = std::ranges::unique(map.pieces, {}, &ScriptSnapshot::Piece::at);
    map.pieces.erase(twice.begin(), twice.end());
    place(map, 0);
    for (std::vector<Item>* const list : {&inside->items, &map.loose})
        for (Item& item : *list)
            if (item.at) {
                const auto piece = std::ranges::upper_bound(map.pieces, item.at, std::less<>(), &ScriptSnapshot::Piece::at) - 1;
                item.offset = piece->offset + static_cast<std::uint32_t>(item.at - piece->at);
            }
    map.inside = std::move(inside);
    return made;
}

std::shared_ptr<const ScriptSnapshot::Map> ScriptSnapshots::make_map_again() const {
    if (map_->separate)
        return nullptr;
    std::vector<ParamId> changed;
    if (const auto changes = nodes_.value_changes(map_->value_changes)) {
        changed.assign(changes->begin(), changes->end());
    } else {  // every one may have
        for (const Item& item : map_->loose)
            changed.push_back({item.entry.index, item.entry.generation});
        changed.insert(changed.end(), map_->addresses.begin() + std::ssize(map_->inside->addresses), map_->addresses.end());
        nodes_.each_value([&](ParamId id) {
            if (const program::Param* const p = m_.param(id); p && !p->owner)
                changed.push_back(id);
        });
    }
    std::ranges::sort(changed, {}, [](ParamId id) { return std::pair(id.index, id.generation); });
    const auto twice = std::ranges::unique(changed);
    changed.erase(twice.begin(), twice.end());
    const auto stays = [&](Ref e) {
        return !std::ranges::binary_search(changed, std::pair(e.index, e.generation), {},
                                           [](ParamId id) { return std::pair(id.index, id.generation); });
    };

    auto made = std::make_shared<Map>();
    Map& map = *made;
    map.inside = map_->inside;
    map.edits = map_->edits;
    map.script_places = map_->script_places;
    map.places = nodes_.places();
    map.value_changes = nodes_.value_changes();
    map.pieces = map_->pieces;
    map.bytes = map_->bytes;
    map.first_piece = map_->first_piece;
    map.marked = map_->marked;
    map.arenas = map_->arenas;
    std::vector<Item> fresh;
    std::vector<ParamId> fresh_addresses;
    for (const ParamId id : changed)
        if (const program::Param* const p = m_.param(id); p && !p->owner && nodes_.has(id))
            if (!add_item(map, fresh, fresh_addresses, id, Kind::Param))
                return nullptr;  // the first such value: nothing of the last map serves

    // A chunk only gets more in use: what the last map has of it stays where it is in the copies.
    const std::less<> before;
    const auto lies_in = [&](const std::byte* at, const ScriptSnapshot::Piece& p) {
        return !before(at, p.at) && before(at, p.at + p.bytes);
    };
    const std::size_t old = map.pieces.size();
    for (const auto& arena : map.arenas)
        arena->each_chunk([&](std::span<const std::byte> chunk) {
            for (std::size_t n = 0; n < old && !chunk.empty(); ++n)
                if (lies_in(chunk.data(), map.pieces[n]))
                    chunk = chunk.subspan(std::min<std::size_t>(map.pieces[n].bytes, chunk.size()));
            if (!chunk.empty())
                map.pieces.push_back({chunk.data(), static_cast<std::uint32_t>(chunk.size()), 0});
        });
    place(map, old);
    for (Item& item : fresh)
        if (item.at) {
            const auto piece = std::ranges::find_if(map.pieces, [&](const auto& p) { return lies_in(item.at, p); });
            item.offset = piece->offset + static_cast<std::uint32_t>(item.at - piece->at);
        }
    const auto number_of = [](const Item& item) { return item.entry.index; };
    map.loose.reserve(map_->loose.size() + fresh.size());
    std::ranges::copy_if(map_->loose, std::back_inserter(map.loose), stays, &Item::entry);
    const auto middle = std::ssize(map.loose);
    map.loose.insert(map.loose.end(), fresh.begin(), fresh.end());
    std::ranges::inplace_merge(map.loose, map.loose.begin() + middle, {}, number_of);
    number(nodes_, map.loose, map.loose_sized);
    const auto loose_ones = std::ssize(map.inside->addresses);
    std::ranges::copy_if(map_->addresses, std::back_inserter(map.addresses), stays);
    const auto fresh_ones = std::ssize(map.addresses);
    map.addresses.insert(map.addresses.end(), fresh_addresses.begin(), fresh_addresses.end());
    std::ranges::inplace_merge(map.addresses.begin() + loose_ones, map.addresses.begin() + fresh_ones, map.addresses.end(), {},
                               &ParamId::index);
    return made;
}

bool ScriptSnapshots::marks_hold(const Map& map) const {
    const Marks& marks = nodes_.marks();
    return last_.map_ && last_.map_->inside == map.inside && !marks.all() && marks.cleared() == marked_since_;
}

template <typename Name, typename F>
void ScriptSnapshots::each_once(std::size_t count, const Name& name, const F& f) {
    once_.assign((count + 63) / 64, 0);
    name([this](std::size_t n) { once_[n / 64] |= std::uint64_t{1} << n % 64; });
    for (std::size_t w = 0; w < once_.size(); ++w)
        for (std::uint64_t bits = once_[w]; bits != 0; bits &= bits - 1)
            f(w * 64 + static_cast<std::size_t>(std::countr_zero(bits)));
}

void ScriptSnapshots::take_state(const Map& map, SharedBytes& state, bool marked) {
    if (!marked) {
        SharedBytes::Writer writer(state);
        for (const ScriptSnapshot::Piece& p : map.pieces)  // each begins where the one before it ends
            writer.add(p.at, p.bytes);
        state = writer.finish();
        return;
    }
    const std::size_t was = state.size();
    if (was != map.bytes)
        state.resize(map.bytes);
    const auto changed = [&](const auto& add) {
        map.marked.each(nodes_.marks().memory(), add);
        if (was != map.bytes)
            for (std::size_t g = was / SharedBytes::Grain; g < SharedBytes::grains(map.bytes); ++g)
                add(g);
    };
    each_once(SharedBytes::grains(map.bytes), changed, [&](std::size_t g) {
        const std::size_t begin = g * SharedBytes::Grain, end = std::min<std::size_t>(begin + SharedBytes::Grain, map.bytes);
        const ScriptSnapshot::Piece* p = &map.pieces[map.first_piece[g]];
        if (p->offset + p->bytes >= end)  // in one piece, as nearly all are
            return state.put(g, p->at + (begin - p->offset));
        SharedBytes::Bytes now;
        for (std::size_t at = begin; at < end; ++p) {
            const std::size_t in = at - p->offset, n = std::min(p->bytes - in, end - at);
            std::memcpy(now.data() + (at - begin), p->at + in, n);
            at += n;
        }
        state.put(g, now.data());
    });
}

void ScriptSnapshots::take_sized(const Sized& sized, SharedList<ValueGroup>& groups, bool marked) {
    groups.shorten(sized.groups());
    const auto changed = [&](const auto& add) {
        if (marked)
            return sized.marked.each(nodes_.marks().objects(), [&](std::uint32_t n) {
                const auto was = groups[n / ValueGroup::Values].value(n % ValueGroup::Values);
                if (!std::ranges::equal(was, sized.values[n]->bytes()))
                    add(n / ValueGroup::Values);
            });
        for (std::size_t g = 0; g < sized.groups(); ++g)
            add(g);
    };
    each_once(sized.groups(), changed, [&](std::size_t g) {
        ValueGroup now;
        for (std::size_t i = 0; i < ValueGroup::Values; ++i) {
            if (const std::size_t n = g * ValueGroup::Values + i; n < sized.values.size()) {
                const auto bytes = sized.values[n]->bytes();
                now.bytes.insert(now.bytes.end(), bytes.begin(), bytes.end());
            }
            now.ends[i] = static_cast<std::uint32_t>(now.bytes.size());
        }
        if (g >= groups.size() || !(groups[g] == now))
            groups.set(g, std::make_shared<const ValueGroup>(std::move(now)));
    });
}

void ScriptSnapshots::take(ScriptSnapshot& into) {
    const auto& map = this->map();
    const bool marked = marks_hold(*map), same_loose = last_.map_ == map;
    look_at_all();  // until this is done: a copy can run out of memory on the way
    last_.map_ = map;
    take_state(*map, last_.state_, marked);
    take_sized(map->inside->sized, last_.sized_, marked);
    take_sized(map->loose_sized, last_.loose_sized_, marked && same_loose);
    marked_since_ = nodes_.marks().clear();
    into = last_;
}

std::optional<Difference> ScriptSnapshots::check(const ScriptSnapshot& from) {
    if (fits(*from.map_)) return {};
    // Checking structure needs only the roots. Build a full map on the next capture.
    const bool mapped = map_ && fits(*map_);
    if (!mapped && (edits_ != m_.edits() || script_places_ != nodes_.script_places())) {
        roots_.clear();
        m_.each_root([&](program::BehaviorId id, const program::Behavior& b) {
            roots_.push_back({id, b.structure_version});
        });
        edits_ = m_.edits();
        script_places_ = nodes_.script_places();
    }
    const auto& roots = mapped ? map_->inside->roots : roots_;
    const auto& theirs = from.map_->inside->roots;
    const auto [then, today] = std::ranges::mismatch(theirs, roots);
    if (then == theirs.end() && today == roots.end()) return {};
    const ScriptSnapshot::Root& root = then != theirs.end() ? *then : *today;
    const program::Behavior* const b = m_.behavior(root.id);
    return Difference{Difference::What::Script, root.id, Kind::Behavior, b ? b->object_id : 0};
}

std::optional<Difference> ScriptSnapshots::check_values(const ScriptSnapshot& from, const FindValue& find,
                                                         std::span<const std::uint32_t> creating) {
    const Map& map = *from.map_;
    if (!fits(map))
        for (const Item& item : map.inside->items)
            if (auto d = match(item, find, creating, nullptr)) return d;
    for (const std::uint32_t n : away(from.map_))
        if (auto d = match(map.loose[n], find, creating, nullptr)) return d;
    return {};
}

const std::vector<std::uint32_t>& ScriptSnapshots::away(const std::shared_ptr<const Map>& map) {
    if (away_.map != map) {
        away_.list.clear();
        away_.since = map->value_changes;
        away_.map = map;
    }
    auto& list = away_.list;
    const auto changes = fits(*map) ? nodes_.value_changes(away_.since) : std::nullopt;
    if (!changes) {
        list.resize(map->loose.size());
        std::iota(list.begin(), list.end(), 0u);
    } else if (!changes->empty()) {
        for (const ParamId id : *changes)
            if (const auto at = std::ranges::lower_bound(map->loose, id.index, {}, [](const Item& item) { return item.entry.index; });
                at != map->loose.end() && at->entry == id)
                list.push_back(static_cast<std::uint32_t>(at - map->loose.begin()));
        std::ranges::sort(list);
        const auto twice = std::ranges::unique(list);
        list.erase(twice.begin(), twice.end());
    }
    away_.since = nodes_.value_changes();
    return list;
}

std::optional<Difference> ScriptSnapshots::match(const Item& item, const FindValue& find,
                                                 std::span<const std::uint32_t> creating,
                                                 std::vector<Target>* targets) const {
    auto missing = [&] { return Difference{Difference::What::Gone, item.entry, item.kind, item.object}; };
    Ref e = item.entry;
    if (item.kind == Kind::Param) {
        if (!nodes_.has(e)) {
            if (std::ranges::find(creating, item.object) != creating.end()) return {};
            if (find) e = find(item.object);
        }
        const auto id = m_.as_param(e);
        const auto* p = m_.param(id);
        if (!p || p->type != item.type) return missing();
        if (!item.at) {
            const auto* v = nodes_.value(id);
            if (!v || (v->kind != ValueKind::Sized && !plain_buffer(m_, id))) return missing();
            if (targets) targets->push_back({nullptr, id});
            return {};
        }
    }
    const auto state = state_of(nodes_, e, item.kind);
    if (state.size() != item.bytes) return missing();
    if (targets) targets->push_back({state.data(), {}});
    return {};
}

void ScriptSnapshots::put_state(const ScriptSnapshot& from, bool marked) {
    const Map& map = *from.map_;
    const std::size_t known = marked ? std::min(from.state_.size(), last_.state_.size()) / SharedBytes::Grain : 0;
    const auto changed = [&](const auto& add) {
        if (marked) {
            map.marked.each(nodes_.marks().memory(), add);
            from.state_.each_other(last_.state_, add);
        }
        if (!marked || from.state_.size() != last_.state_.size())
            for (std::size_t g = known; g < SharedBytes::grains(map.bytes); ++g)
                add(g);
    };
    each_once(SharedBytes::grains(map.bytes), changed, [&](std::size_t g) {
        std::size_t at = g * SharedBytes::Grain;
        auto grain = from.state_.from(at);
        for (const ScriptSnapshot::Piece* p = &map.pieces[map.first_piece[g]]; !grain.empty(); ++p) {
            const std::size_t in = at - p->offset, n = std::min(p->bytes - in, grain.size());
            std::memcpy(nodes_.marks().write(p->at + in, n), grain.data(), n);
            grain = grain.subspan(n);
            at += n;
        }
    });
}

// `last`: what the values were when the marks were taken away last; null: nobody knows.
void ScriptSnapshots::put_sized(const Sized& sized, const SharedList<ValueGroup>& from, const SharedList<ValueGroup>* last) {
    const auto changed = [&](const auto& add) {
        const auto group = [&](std::size_t g) {
            for (std::size_t n = g * ValueGroup::Values; n < std::min((g + 1) * ValueGroup::Values, sized.ids.size()); ++n)
                add(n);
        };
        if (last) {
            sized.marked.each(nodes_.marks().objects(), add);
            from.each_other(*last, group);
        } else {
            for (std::size_t g = 0; g < sized.groups(); ++g)
                group(g);
        }
    };
    each_once(sized.ids.size(), changed, [&](std::size_t n) {
        const auto bytes = from[n / ValueGroup::Values].value(n % ValueGroup::Values);
        if (ParamValue& v = *sized.values[n]; v.size == static_cast<std::int32_t>(bytes.size()))
            std::ranges::copy(bytes, nodes_.write(v));
        else
            nodes_.assign(sized.ids[n], bytes);
    });
}

std::optional<Difference> ScriptSnapshots::put_back(const ScriptSnapshot& from, const FindValue& find) {
    if (const std::optional<Difference> d = check(from))
        return d;
    const Map& map = *from.map_;
    const auto put = [&](const Item& item, const Target& to, bool loose) {
        if (item.at)
            from.state_.read(item.offset, nodes_.marks().write(to.at, item.bytes), item.bytes);
        else
            nodes_.assign(to.sized, from.sized(item, loose));
    };
    // First all places, then the first write.
    const bool fit = fits(map), marked = fit && marks_hold(map), same_loose = last_.map_ == from.map_;
    std::vector<Target> targets, loose;
    if (!fit)
        for (const Item& item : map.inside->items)
            if (auto d = match(item, find, {}, &targets)) return d;
    const std::vector<std::uint32_t>& away = this->away(from.map_);
    for (const std::uint32_t n : away)
        if (auto d = match(map.loose[n], find, {}, &loose)) return d;
    look_at_all();  // until this is done
    if (fit) {
        // This writes where a loose value was, too: into its place, into one nobody has now, or into one that another
        // loose value has, which gets its own below.
        put_state(from, marked);
        put_sized(map.inside->sized, from.sized_, marked ? &last_.sized_ : nullptr);
        if (away.empty()) {
            put_sized(map.loose_sized, from.loose_sized_, marked && same_loose ? &last_.loose_sized_ : nullptr);
        } else {
            auto next = away.begin();
            for (std::uint32_t n = 0; n < map.loose.size(); ++n)
                if (next != away.end() && *next == n)
                    ++next;
                else if (!map.loose[n].at)
                    nodes_.assign(program::ParamId{map.loose[n].entry.index, map.loose[n].entry.generation}, from.sized(map.loose[n], true));
        }
    } else {
        for (std::size_t i = 0; i < targets.size(); ++i)
            put(map.inside->items[i], targets[i], false);
    }
    last_ = from;
    marked_since_ = nodes_.marks().clear();
    if (!fit)
        nodes_.marks().add_all();
    // These stay marked: they do not lie where the copy says.
    for (std::size_t i = 0; i < away.size(); ++i)
        put(map.loose[away[i]], loose[i], true);
    nodes_.rebuild_indexes();
    return {};
}

std::optional<Difference> ScriptSnapshots::compare(const ScriptSnapshot& a, const ScriptSnapshot& b) {
    if (a.map_ == b.map_ && a.state_ == b.state_ && a.sized_.same(b.sized_) && a.loose_sized_.same(b.loose_sized_))
        return {};
    const auto& roots_a = a.map_->inside->roots;
    const auto& roots_b = b.map_->inside->roots;
    const auto [ra, rb] = std::ranges::mismatch(roots_a, roots_b);
    if (ra != roots_a.end() || rb != roots_b.end())
        return Difference{Difference::What::Script, ra != roots_a.end() ? ra->id : rb->id, Kind::Behavior, 0};
    struct Listed {
        const Item* item;
        bool loose;
    };
    const auto flat_a = a.state_.flat(), flat_b = b.state_.flat();
    const auto content = [](const ScriptSnapshot& s, const std::vector<unsigned char>& flat, const Listed& x) {
        return x.item->at ? std::span<const std::uint8_t>(flat).subspan(x.item->offset, x.item->bytes) : s.sized(*x.item, x.loose);
    };
    // Both lists go by entry number. A value made again with its old CK_ID has another entry: such are paired after.
    const auto part = [&](const Listed& in_a, const Listed& in_b) -> std::optional<Difference> {
        const Item& x = *in_a.item;
        const auto ca = content(a, flat_a, in_a);
        const auto cb = content(b, flat_b, in_b);
        const auto [da, db] = std::ranges::mismatch(ca, cb);
        if (da == ca.end() && db == cb.end())
            return {};
        return Difference{ca.size() == cb.size() || !x.at ? Difference::What::State : Difference::What::Gone, x.entry, x.kind,
                          x.object, static_cast<std::uint32_t>(da - ca.begin())};
    };
    const auto all = [](const Map& map) {
        std::vector<Listed> list;
        for (const Item& item : map.inside->items) list.push_back({&item, false});
        for (const Item& item : map.loose) list.push_back({&item, true});
        std::ranges::inplace_merge(list, list.begin() + std::ssize(map.inside->items), {},
                                   [](const Listed& x) { return x.item->entry.index; });
        return list;
    };
    const auto items_a = all(*a.map_), items_b = all(*b.map_);
    std::vector<Listed> only_a, only_b;
    auto ia = items_a.begin();
    auto ib = items_b.begin();
    while (ia != items_a.end() || ib != items_b.end()) {
        if (ib == items_b.end() || (ia != items_a.end() && ia->item->entry.index < ib->item->entry.index)) {
            only_a.push_back(*ia++);
        } else if (ia == items_a.end() || ia->item->entry.index > ib->item->entry.index) {
            only_b.push_back(*ib++);
        } else if (ia->item->entry != ib->item->entry) {
            only_a.push_back(*ia++);
            only_b.push_back(*ib++);
        } else if (const auto d = part(*ia++, *ib++)) {
            return d;
        }
    }
    const auto object = [](const Listed& x) { return x.item->object; };
    std::ranges::sort(only_a, {}, object);
    std::ranges::sort(only_b, {}, object);
    for (std::size_t i = 0; i < only_a.size() || i < only_b.size(); ++i) {
        const Item* const x = i < only_a.size() ? only_a[i].item : nullptr;
        const Item* const y = i < only_b.size() ? only_b[i].item : nullptr;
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
