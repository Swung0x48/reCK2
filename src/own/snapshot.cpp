#include "reck2/own/snapshot.hpp"

#include <algorithm>
#include <cstring>
#include <functional>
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

std::byte* bytes_of(void* p) {
    return static_cast<std::byte*>(p);
}

// What lies where the state of an entry is now, a value of its own size left out; empty: it has none.
std::span<std::byte> state_of(const Nodes& nodes, Ref entry, Kind kind) {
    switch (kind) {
    case Kind::Behavior:
        if (NodeRecord* const r = nodes.node({entry.index, entry.generation}))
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
            return {bytes_of(v->data.get()), static_cast<std::size_t>(v->size)};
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
    if (!map_ || !current(*map_))
        map_ = make_map(map_ && !map_->separate && fits(*map_));
    return map_;
}

std::shared_ptr<const ScriptSnapshot::Map> ScriptSnapshots::make_map(bool again) const {
    auto made = std::make_shared<Map>();
    Map& map = *made;
    std::vector<Item> items;
    std::vector<std::span<std::byte>> memory;  // the block of every record, and the words that are alone
    const Block* block = nullptr;
    const auto add = [&](Ref e, Kind kind, std::vector<Item>& to) {
        const ParamId id = m_.as_param(e);
        ParamValue* const v = nodes_.value(id);
        const program::Guid type = v ? m_.param(id)->type : program::Guid{};
        const bool plain = v && v->kind == ValueKind::Address && plain_buffer(m_, id);
        if (v && !plain && (v->kind == ValueKind::Address || (indirect_ && indirect_(id)))) {
            map.addresses.push_back(id);
            map.separate |= v->kind == ValueKind::Fixed;
            return;
        }
        if (v && (plain || v->kind == ValueKind::Sized)) {
            to.push_back({e, kind, object_of(m_, e, kind), type, nullptr, static_cast<std::uint32_t>(map.sized.size()), 0});
            map.sized.push_back(v);
            map.sized_ids.push_back(id);
            return;
        }
        const std::span<std::byte> state = state_of(nodes_, e, kind);
        if (state.empty())
            return;
        to.push_back({e, kind, object_of(m_, e, kind), type, state.data(), 0, static_cast<std::uint32_t>(state.size())});
        if (kind == Kind::Behavior) {
            const Block& of = nodes_.find(m_.as_behavior(e))->memory;
            if (!block || *block != of)
                memory.emplace_back(of.get(), block_bytes(of));
            block = &of;
        } else if (kind == Kind::Param) {
            if ((map.arenas.empty() || map.arenas.back() != v->arena) && std::ranges::find(map.arenas, v->arena) == map.arenas.end())
                map.arenas.push_back(v->arena);
        } else {
            memory.push_back(state);
        }
    };

    const auto first = [](const auto& list, std::size_t n) {
        const auto part = std::span(list).first(n);
        return std::vector(part.begin(), part.end());
    };
    if (again) {
        map.roots = map_->roots;
        map.pieces = map_->pieces;
        map.bytes = map_->bytes;
        map.items = map_->items;
        map.script_sized = map_->script_sized;
        map.script_addresses = map_->script_addresses;
        map.sized = first(map_->sized, map.script_sized);
        map.sized_ids = first(map_->sized_ids, map.script_sized);
        map.addresses = first(map_->addresses, map.script_addresses);
        map.arenas = map_->arenas;
    }
    const auto belongs = [&](ParamId id) {
        const auto* const p = m_.param(id);
        return p && p->owner;
    };
    if (!again) {
        for (std::uint32_t i = 0; i < m_.entry_count(); ++i) {
            const Ref e = m_.entry(i);
            const Kind kind = m_.kind(e).value_or(Kind::Prototype);
            if (kind == Kind::Behavior && !m_.behavior(m_.as_behavior(e))->parent)
                map.roots.push_back({m_.as_behavior(e), m_.behavior(m_.as_behavior(e))->structure_version});
            if (kind != Kind::Param || belongs(m_.as_param(e)))
                add(e, kind, items);
        }
        map.script_sized = map.sized.size();
        map.script_addresses = map.addresses.size();
    }
    nodes_.each_value([&](ParamId id) {
        if (!belongs(id))
            add(id, Kind::Param, map.loose);
    });
    map.edits = m_.edits();
    map.places = nodes_.places();
    map.script_places = nodes_.script_places();

    // A custom pointer subtype in a fixed arena precludes copying the
    // whole arena. Build pieces only for the individual plain values.
    if (map.separate) {
        if (again)  // the first such value: nothing of the last map serves
            return make_map(false);
        for (std::vector<Item>* const list : {&items, &map.loose})
            for (Item& item : *list) {
                if (!item.at) continue;
                item.offset = map.bytes;
                map.pieces.push_back({item.at, item.bytes, item.offset});
                map.bytes += item.bytes;
            }
        map.items = std::make_shared<const std::vector<Item>>(std::move(items));
        return made;
    }
    const std::less<> before;
    const auto lies_in = [&](const std::byte* at, const ScriptSnapshot::Piece& p) {
        return !before(at, p.at) && before(at, p.at + p.bytes);
    };
    // A chunk only gets more in use: what the last map has of it stays where it is in the copies.
    for (const auto& arena : map.arenas)
        arena->each_chunk([&](std::span<std::byte> chunk) {
            for (const ScriptSnapshot::Piece& p : map.pieces)
                if (!chunk.empty() && lies_in(chunk.data(), p))
                    chunk = chunk.subspan(std::min<std::size_t>(p.bytes, chunk.size()));
            if (!chunk.empty())
                memory.push_back(chunk);
        });
    // Once each, sorted by address, in which order they are found again.
    std::ranges::sort(memory, before, [](std::span<std::byte> s) { return s.data(); });
    const auto twice = std::ranges::unique(memory, {}, [](std::span<std::byte> s) { return s.data(); });
    memory.erase(twice.begin(), twice.end());
    for (const std::span<std::byte> s : memory) {
        map.pieces.push_back({s.data(), static_cast<std::uint32_t>(s.size()), map.bytes});
        map.bytes += static_cast<std::uint32_t>(s.size());
    }
    auto pieces = map.pieces;
    std::ranges::sort(pieces, before, &ScriptSnapshot::Piece::at);
    auto piece = pieces.begin();
    for (std::vector<Item>* const list : {&items, &map.loose})
        for (Item& item : *list) {
            if (!item.at)
                continue;
            if (!lies_in(item.at, *piece))
                piece = std::ranges::upper_bound(pieces, item.at, before, &ScriptSnapshot::Piece::at) - 1;
            item.offset = piece->offset + static_cast<std::uint32_t>(item.at - piece->at);
        }
    if (!again)
        map.items = std::make_shared<const std::vector<Item>>(std::move(items));
    return made;
}

void ScriptSnapshots::take(ScriptSnapshot& into) {
    into.map_ = map();
    SharedBytes::Writer state(last_.state_);
    for (const ScriptSnapshot::Piece& p : into.map_->pieces)  // each begins where the one before it ends
        state.add(p.at, p.bytes);
    into.state_ = state.finish();
    buffer_.clear();
    sizes_.clear();
    for (const ParamValue* const v : into.map_->sized) {
        buffer_.insert(buffer_.end(), v->data.get(), v->data.get() + v->size);
        sizes_.push_back(static_cast<std::uint32_t>(buffer_.size()));
    }
    into.sized_ = SharedBytes(buffer_, last_.sized_);
    into.ends_ = last_.ends_ && *last_.ends_ == sizes_ ? last_.ends_ : std::make_shared<const std::vector<std::uint32_t>>(sizes_);
    last_ = into;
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
    const auto& roots = mapped ? map_->roots : roots_;
    const auto [then, today] = std::ranges::mismatch(from.map_->roots, roots);
    if (then == from.map_->roots.end() && today == roots.end()) return {};
    const ScriptSnapshot::Root& root = then != from.map_->roots.end() ? *then : *today;
    const program::Behavior* const b = m_.behavior(root.id);
    return Difference{Difference::What::Script, root.id, Kind::Behavior, b ? b->object_id : 0};
}

std::optional<Difference> ScriptSnapshots::check_values(const ScriptSnapshot& from, const FindValue& find,
                                                         std::span<const std::uint32_t> creating) {
    if (in_place(from)) return {};
    if (!fits(*from.map_))
        if (auto d = match(*from.map_->items, find, creating, nullptr)) return d;
    return match(from.map_->loose, find, creating, nullptr);
}

std::optional<Difference> ScriptSnapshots::match(std::span<const Item> items, const FindValue& find,
                                                 std::span<const std::uint32_t> creating,
                                                 std::vector<Target>* targets) const {
    for (const Item& item : items) {
        auto missing = [&] { return Difference{Difference::What::Gone, item.entry, item.kind, item.object}; };
        Ref e = item.entry;
        if (item.kind == Kind::Param) {
            if (!nodes_.has(e)) {
                if (std::ranges::find(creating, item.object) != creating.end()) continue;
                if (find) e = find(item.object);
            }
            const auto id = m_.as_param(e);
            const auto* p = m_.param(id);
            if (!p || p->type != item.type) return missing();
            if (!item.at) {
                const auto* v = nodes_.value(id);
                if (!v || (v->kind != ValueKind::Sized && !plain_buffer(m_, id))) return missing();
                if (targets) targets->push_back({nullptr, id});
                continue;
            }
        }
        auto state = state_of(nodes_, e, item.kind);
        if (state.size() != item.bytes) return missing();
        if (targets) targets->push_back({state.data(), {}});
    }
    return {};
}

std::optional<Difference> ScriptSnapshots::put_back(const ScriptSnapshot& from, const FindValue& find) {
    if (const std::optional<Difference> d = check(from))
        return d;
    const Map& map = *from.map_;
    // The bytes of a value with a size of its own.
    const auto assign = [&](ParamId id, ParamValue& v, std::uint32_t number) {
        const auto& ends = *from.ends_;
        const std::uint32_t begin = number == 0 ? 0 : ends[number - 1], size = ends[number] - begin;
        if (v.size != static_cast<std::int32_t>(size))
            nodes_.resize(id, static_cast<std::int32_t>(size));
        from.sized_.read(begin, v.data.get(), size);
    };
    const auto put = [&](const std::vector<Item>& items, const std::vector<Target>& targets) {
        for (std::size_t i = 0; i < items.size(); ++i) {
            if (!items[i].at)
                assign(targets[i].sized, *nodes_.value(targets[i].sized), items[i].offset);
            else
                from.state_.read(items[i].offset, targets[i].at, items[i].bytes);
        }
    };
    // First all places, then the first write.
    const bool fit = fits(map);
    std::vector<Target> targets, loose;
    if (!fit)
        if (auto d = match(*map.items, find, {}, &targets)) return d;
    if (auto d = match(map.loose, find, {}, &loose)) return d;
    if (fit) {
        // This writes where a loose value was, too: into its place, into one nobody has now, or into one that another
        // loose value has, which gets its own below.
        for (const ScriptSnapshot::Piece& p : map.pieces)
            from.state_.read(p.offset, p.at, p.bytes);
        for (std::uint32_t i = 0; i < map.script_sized; ++i)
            assign(map.sized_ids[i], *map.sized[i], i);
    } else {
        put(*map.items, targets);
    }
    put(map.loose, loose);
    nodes_.rebuild_indexes();
    last_ = from;
    return {};
}

std::optional<Difference> ScriptSnapshots::compare(const ScriptSnapshot& a, const ScriptSnapshot& b) {
    if (a.map_ == b.map_ && a.state_ == b.state_ && *a.ends_ == *b.ends_ && a.sized_ == b.sized_)
        return {};
    const auto [ra, rb] = std::ranges::mismatch(a.map_->roots, b.map_->roots);
    if (ra != a.map_->roots.end() || rb != b.map_->roots.end())
        return Difference{Difference::What::Script, ra != a.map_->roots.end() ? ra->id : rb->id, Kind::Behavior, 0};
    struct Flat {
        std::vector<unsigned char> state, sized;
        const std::vector<std::uint32_t>& ends;
    };
    const Flat fa{a.state_.flat(), a.sized_.flat(), *a.ends_}, fb{b.state_.flat(), b.sized_.flat(), *b.ends_};
    const auto content = [](const Flat& s, const Item& item) {
        if (item.at)
            return std::span(s.state).subspan(item.offset, item.bytes);
        const std::uint32_t begin = item.offset == 0 ? 0 : s.ends[item.offset - 1];
        return std::span(s.sized).subspan(begin, s.ends[item.offset] - begin);
    };
    // Both lists go by entry number. A value made again with its old CK_ID has another entry: such are paired after.
    const auto part = [&](const Item& x, const Item& y) -> std::optional<Difference> {
        const auto ca = content(fa, x);
        const auto cb = content(fb, y);
        const auto [da, db] = std::ranges::mismatch(ca, cb);
        if (da == ca.end() && db == cb.end())
            return {};
        return Difference{ca.size() == cb.size() || !x.at ? Difference::What::State : Difference::What::Gone, x.entry, x.kind,
                          x.object, static_cast<std::uint32_t>(da - ca.begin())};
    };
    const auto all = [](const Map& map) {
        std::vector<const Item*> list;
        for (const std::vector<Item>* const items : {map.items.get(), &map.loose})
            for (const Item& item : *items) list.push_back(&item);
        std::ranges::inplace_merge(list, list.begin() + std::ssize(*map.items), {}, [](const Item* i) { return i->entry.index; });
        return list;
    };
    const auto items_a = all(*a.map_), items_b = all(*b.map_);
    std::vector<const Item*> only_a, only_b;
    auto ia = items_a.begin();
    auto ib = items_b.begin();
    while (ia != items_a.end() || ib != items_b.end()) {
        if (ib == items_b.end() || (ia != items_a.end() && (*ia)->entry.index < (*ib)->entry.index)) {
            only_a.push_back(*ia++);
        } else if (ia == items_a.end() || (*ia)->entry.index > (*ib)->entry.index) {
            only_b.push_back(*ib++);
        } else if ((*ia)->entry != (*ib)->entry) {
            only_a.push_back(*ia++);
            only_b.push_back(*ib++);
        } else if (const auto d = part(**ia++, **ib++)) {
            return d;
        }
    }
    std::ranges::sort(only_a, {}, &Item::object);
    std::ranges::sort(only_b, {}, &Item::object);
    for (std::size_t i = 0; i < only_a.size() || i < only_b.size(); ++i) {
        const Item* const x = i < only_a.size() ? only_a[i] : nullptr;
        const Item* const y = i < only_b.size() ? only_b[i] : nullptr;
        if (!x || !y || x->object != y->object || x->kind != Kind::Param || y->kind != Kind::Param || x->type != y->type) {
            const Item& alone = !y || (x && x->object < y->object) ? *x : *y;
            return Difference{Difference::What::Gone, alone.entry, alone.kind, alone.object};
        }
        if (const auto d = part(*x, *y))
            return d;
    }
    return {};
}

}  // namespace reck2::own
