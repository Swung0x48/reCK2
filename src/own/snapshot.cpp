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

const std::shared_ptr<const ScriptSnapshot::Map>& ScriptSnapshots::map() {
    if (!map_ || !current(*map_))
        map_ = make_map();
    return map_;
}

std::shared_ptr<const ScriptSnapshot::Map> ScriptSnapshots::make_map() const {
    auto made = std::make_shared<Map>();
    Map& map = *made;
    map.edits = m_.edits();
    map.places = nodes_.places();
    // The block of every record and the chunks of every arena, once each: sorted by address, in which order they are
    // found again.
    std::vector<std::span<std::byte>> memory;
    const Block* block = nullptr;
    const ValueArena* arena = nullptr;
    bool separate = false;
    for (std::uint32_t i = 0; i < m_.entry_count(); ++i) {
        const Ref e = m_.entry(i);
        const Kind kind = m_.kind(e).value_or(Kind::Prototype);
        if (kind == Kind::Behavior && !m_.behavior(m_.as_behavior(e))->parent)
            map.roots.push_back({m_.as_behavior(e), m_.behavior(m_.as_behavior(e))->structure_version});
        const ParamValue* const v = nodes_.value(m_.as_param(e));
        const program::Guid type = v ? m_.param(m_.as_param(e))->type : program::Guid{};
        const bool plain = v && v->kind == ValueKind::Address && plain_buffer(m_, m_.as_param(e));
        if (v && !plain && (v->kind == ValueKind::Address || (indirect_ && indirect_(m_.as_param(e))))) {
            map.addresses.push_back(m_.as_param(e));
            separate |= v->kind == ValueKind::Fixed;
            continue;
        }
        if (v && (plain || v->kind == ValueKind::Sized)) {
            map.items.push_back({e, kind, object_of(m_, e, kind), type, nullptr, static_cast<std::uint32_t>(map.sized.size()), 0});
            map.sized.push_back(v);
            continue;
        }
        const std::span<std::byte> state = state_of(nodes_, e, kind);
        if (state.empty())
            continue;
        map.items.push_back({e, kind, object_of(m_, e, kind), type, state.data(), 0, static_cast<std::uint32_t>(state.size())});
        if (kind == Kind::Behavior) {
            const Block& of = nodes_.find(m_.as_behavior(e))->memory;
            if (!block || *block != of)
                memory.emplace_back(of.get(), block_bytes(of));
            block = &of;
        } else if (kind == Kind::Param) {
            if (arena != v->arena.get())
                v->arena->each_chunk([&](std::span<std::byte> chunk) { memory.push_back(chunk); });
            arena = v->arena.get();
        } else {
            memory.push_back(state);
        }
    }
    // A custom pointer subtype in a fixed arena precludes copying the
    // whole arena. Build pieces only for the individual plain values.
    if (separate) {
        for (auto& item : map.items) {
            if (!item.at) continue;
            item.offset = map.bytes;
            map.pieces.push_back({item.at, item.bytes, item.offset});
            map.bytes += item.bytes;
        }
        return made;
    }
    const std::less<> before;
    std::ranges::sort(memory, before, [](std::span<std::byte> s) { return s.data(); });
    const auto twice = std::ranges::unique(memory, {}, [](std::span<std::byte> s) { return s.data(); });
    memory.erase(twice.begin(), twice.end());
    for (const std::span<std::byte> s : memory) {
        map.pieces.push_back({s.data(), static_cast<std::uint32_t>(s.size()), map.bytes});
        map.bytes += static_cast<std::uint32_t>(s.size());
    }
    const auto lies_in = [&](const std::byte* at, const ScriptSnapshot::Piece& p) {
        return !before(at, p.at) && before(at, p.at + p.bytes);
    };
    auto piece = map.pieces.begin();
    for (Item& item : map.items) {
        if (!item.at)
            continue;
        if (!lies_in(item.at, *piece))
            piece = std::ranges::upper_bound(map.pieces, item.at, before, &ScriptSnapshot::Piece::at) - 1;
        item.offset = piece->offset + static_cast<std::uint32_t>(item.at - piece->at);
    }
    return made;
}

void ScriptSnapshots::take(ScriptSnapshot& into) {
    into.map_ = map();
    into.state_.clear();
    into.state_.reserve(into.map_->bytes);
    for (const ScriptSnapshot::Piece& p : into.map_->pieces)  // each begins where the one before it ends
        into.state_.insert(into.state_.end(), p.at, p.at + p.bytes);
    into.sized_.clear();
    into.ends_.clear();
    for (const ParamValue* const v : into.map_->sized) {
        const auto* const at = reinterpret_cast<const std::byte*>(v->data.get());
        into.sized_.insert(into.sized_.end(), at, at + v->size);
        into.ends_.push_back(static_cast<std::uint32_t>(into.sized_.size()));
    }
}

std::optional<Difference> ScriptSnapshots::check(const ScriptSnapshot& from) {
    if (from.map_ == map_ && current(*from.map_)) return {};
    // Recreating a table cell invalidates the copy addresses. Checking
    // structure needs only the roots. Build a full map on the next capture.
    if ((!map_ || !current(*map_)) && (edits_ != m_.edits() || places_ != nodes_.places())) {
        roots_.clear();
        m_.each_root([&](program::BehaviorId id, const program::Behavior& b) {
            roots_.push_back({id, b.structure_version});
        });
        edits_ = m_.edits();
        places_ = nodes_.places();
    }
    const auto& roots = map_ && current(*map_) ? map_->roots : roots_;
    const auto [then, today] = std::ranges::mismatch(from.map_->roots, roots);
    if (then == from.map_->roots.end() && today == roots.end()) return {};
    const ScriptSnapshot::Root& root = then != from.map_->roots.end() ? *then : *today;
    const program::Behavior* const b = m_.behavior(root.id);
    return Difference{Difference::What::Script, root.id, Kind::Behavior, b ? b->object_id : 0};
}

std::optional<Difference> ScriptSnapshots::check_values(const ScriptSnapshot& from, const FindValue& find,
                                                         std::span<const std::uint32_t> creating) {
    if (from.map_ == map_ && current(*from.map_)) return {};
    return match(*from.map_, find, creating, nullptr);
}

std::optional<Difference> ScriptSnapshots::match(const Map& map, const FindValue& find,
                                                 std::span<const std::uint32_t> creating,
                                                 std::vector<Target>* targets) const {
    for (const Item& item : map.items) {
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
    const auto sized = [&from](std::uint32_t number) {
        const std::uint32_t begin = number == 0 ? 0 : from.ends_[number - 1];
        return std::span(reinterpret_cast<const std::uint8_t*>(from.sized_.data()) + begin, from.ends_[number] - begin);
    };
    if (from.map_ == map_ && current(map)) {
        for (const ScriptSnapshot::Piece& p : map.pieces)
            std::memcpy(p.at, from.state_.data() + p.offset, p.bytes);
        for (const Item& item : map.items)
            if (!item.at)
                nodes_.assign({item.entry.index, item.entry.generation}, sized(item.offset));
        nodes_.rebuild_indexes();
        return {};
    }
    // First all places, then the first write.
    if (source_ != from.map_ || bound_edits_ != m_.edits() || bound_places_ != nodes_.places()) {
        source_.reset();
        targets_.clear();
        targets_.reserve(map.items.size());
        if (auto d = match(map, find, {}, &targets_)) return d;
        source_ = from.map_;
        bound_edits_ = m_.edits();
        bound_places_ = nodes_.places();
    }
    for (std::size_t i = 0; i < targets_.size(); ++i) {
        const Item& item = map.items[i];
        if (item.at)
            std::memcpy(targets_[i].at, from.state_.data() + item.offset, item.bytes);
        else
            nodes_.assign(targets_[i].sized, sized(item.offset));
    }
    nodes_.rebuild_indexes();
    return {};
}

std::optional<Difference> ScriptSnapshots::compare(const ScriptSnapshot& a, const ScriptSnapshot& b) {
    if (a.map_ == b.map_ && a.state_ == b.state_ && a.ends_ == b.ends_ && a.sized_ == b.sized_)
        return {};
    const auto [ra, rb] = std::ranges::mismatch(a.map_->roots, b.map_->roots);
    if (ra != a.map_->roots.end() || rb != b.map_->roots.end())
        return Difference{Difference::What::Script, ra != a.map_->roots.end() ? ra->id : rb->id, Kind::Behavior, 0};
    const auto content = [](const ScriptSnapshot& s, const Item& item) {
        if (item.at)
            return std::span(s.state_).subspan(item.offset, item.bytes);
        const std::uint32_t begin = item.offset == 0 ? 0 : s.ends_[item.offset - 1];
        return std::span(s.sized_).subspan(begin, s.ends_[item.offset] - begin);
    };
    // Both lists go by entry number. A value made again with its old CK_ID has another entry: such are paired after.
    const auto part = [&](const Item& x, const Item& y) -> std::optional<Difference> {
        const auto ca = content(a, x);
        const auto cb = content(b, y);
        const auto [da, db] = std::ranges::mismatch(ca, cb);
        if (da == ca.end() && db == cb.end())
            return {};
        return Difference{ca.size() == cb.size() || !x.at ? Difference::What::State : Difference::What::Gone, x.entry, x.kind,
                          x.object, static_cast<std::uint32_t>(da - ca.begin())};
    };
    std::vector<const Item*> only_a, only_b;
    auto ia = a.map_->items.begin();
    auto ib = b.map_->items.begin();
    while (ia != a.map_->items.end() || ib != b.map_->items.end()) {
        if (ib == b.map_->items.end() || (ia != a.map_->items.end() && ia->entry.index < ib->entry.index)) {
            only_a.push_back(&*ia++);
        } else if (ia == a.map_->items.end() || ia->entry.index > ib->entry.index) {
            only_b.push_back(&*ib++);
        } else if (ia->entry != ib->entry) {
            only_a.push_back(&*ia++);
            only_b.push_back(&*ib++);
        } else if (const auto d = part(*ia++, *ib++)) {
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
