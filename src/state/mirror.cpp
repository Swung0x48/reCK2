#include "reck2/state/mirror.hpp"

#include <algorithm>
#include <cstddef>
#include <span>
#include <utility>

#include "reck2/program/flags.hpp"

namespace reck2::state {

using program::BehaviorId;
using program::Module;

namespace {

// Walk order of graph-bytecode.md section 8.2. Each behavior is walked the
// first time it is reached (the root counts as reached): a behavior can sit
// in several children lists, its own included, since AddSubBehavior does not
// take a child out of its old graph. This keeps the walk finite and linear.
// The N0 census walk only skips a graph's own entry among its children.
void walk_behavior(const Module& m, BehaviorId id, std::vector<bool>& reached, std::vector<ItemRef>& out) {
    const program::Behavior& b = *m.behavior(id);
    out.push_back({ItemKind::BehaviorFlags, id, id});
    for (program::IoId io : b.inputs)
        out.push_back({ItemKind::InputIo, io, id});
    for (program::IoId io : b.outputs)
        out.push_back({ItemKind::OutputIo, io, id});
    for (program::ParamId p : b.local_params)
        out.push_back({ItemKind::LocalParam, p, id});
    for (program::ParamId p : b.output_params)
        out.push_back({ItemKind::OutputParam, p, id});
    for (program::ParamInId p : b.input_params)
        out.push_back({ItemKind::InputParam, p, id});
    if (b.target)
        out.push_back({ItemKind::TargetParam, b.target, id});
    // The graph part only for a graph: CK walks m_GraphData, which UseFunction
    // deletes; the program may still hold lists there (graph-bytecode.md 5.2).
    if (b.kind != program::BehaviorKind::Graph)
        return;
    for (program::LinkId l : b.links)
        out.push_back({ItemKind::Link, l, id});
    out.push_back({ItemKind::GraphBookkeeping, id, id});
    for (program::OperationId op_id : b.operations) {
        const program::Operation* op = m.operation(op_id);
        if (!op) {
            // Three positions either way, so the items after it stay aligned.
            // They name no entry: a parameter handle sitting in the list is
            // not the operation's parameter and has no item here.
            out.push_back({ItemKind::OperationOutput, {}, id});
            out.push_back({ItemKind::OperationInput, {}, id});
            out.push_back({ItemKind::OperationInput, {}, id});
            continue;
        }
        out.push_back({ItemKind::OperationOutput, op->out, id});
        out.push_back({ItemKind::OperationInput, op->in1, id});
        out.push_back({ItemKind::OperationInput, op->in2, id});
    }
    for (BehaviorId child : b.children) {
        if (!m.behavior(child) || reached[child.index])
            continue;
        reached[child.index] = true;
        walk_behavior(m, child, reached, out);
    }
}

void put_u32(std::vector<std::uint8_t>& out, std::uint32_t v) {
    for (int i = 0; i < 4; ++i)
        out.push_back(static_cast<std::uint8_t>(v >> (8 * i)));
}

void put_i16(std::vector<std::uint8_t>& out, std::int16_t v) {
    const auto u = static_cast<std::uint16_t>(v);
    out.push_back(static_cast<std::uint8_t>(u));
    out.push_back(static_cast<std::uint8_t>(u >> 8));
}

// Position of the first `id` in `list`, 0xFFFFFFFF when it is not there.
template <typename T>
std::uint32_t position(const std::vector<T>& list, T id) {
    for (std::size_t i = 0; i < list.size(); ++i)
        if (list[i] == id)
            return static_cast<std::uint32_t>(i);
    return program::NoIndex;
}

}  // namespace

// The value of one item. Positions instead of numbers, so the value means the
// same in Ballanced, where objects have CK_IDs instead.
std::vector<std::uint8_t> item_value(const Module& m, const Store& store, const ItemRef& item) {
    std::vector<std::uint8_t> v;
    switch (item.kind) {
    case ItemKind::BehaviorFlags:
        if (const BehaviorRecord* s = store.behavior(m.as_behavior(item.entry))) {
            store.look(item.entry);
            put_u32(v, s->flags());
        }
        break;
    case ItemKind::InputIo:
    case ItemKind::OutputIo:
        if (const std::uint32_t* s = store.io(m.as_io(item.entry)))
            put_u32(v, *s);
        break;
    case ItemKind::LocalParam:
    case ItemKind::OutputParam:
    case ItemKind::OperationOutput: {
        const program::ParamId p = m.as_param(item.entry);
        const own::ParamValue* s = store.param(p);
        if (!s)
            break;
        put_u32(v, s->bits());
        v.insert(v.end(), s->bytes().begin(), s->bytes().end());
        break;
    }
    case ItemKind::InputParam:
    case ItemKind::TargetParam:
    case ItemKind::OperationInput:
        if (const std::uint32_t* s = store.param_in(m.as_param_in(item.entry)))
            put_u32(v, *s);
        break;
    case ItemKind::Link:
        if (const LinkRecord* s = store.link(m.as_link(item.entry))) {
            store.look(item.entry);
            const LinkState state = s->state();
            put_i16(v, state.countdown);
            put_u32(v, state.old_flags);
            put_u32(v, state.object_flags);
        }
        break;
    case ItemKind::GraphBookkeeping: {
        const BehaviorRecord* s = store.behavior(item.behavior);
        const program::Behavior* b = m.behavior(item.behavior);
        if (!s || !b)
            break;
        store.look(item.behavior);
        put_u32(v, static_cast<std::uint32_t>(s->delayed.size()));
        for (program::LinkId l : s->delayed)
            put_u32(v, position(b->links, l));
        put_u32(v, static_cast<std::uint32_t>(s->stack.size()));
        for (BehaviorId c : s->stack)
            put_u32(v, position(b->children, c));
        break;
    }
    }
    return v;
}

std::vector<std::uint8_t> result_of(ItemKind kind, std::span<const std::uint8_t> value) {
    std::vector<std::uint8_t> v(value.begin(), value.end());
    const auto u32 = [&v](std::size_t at) {
        return v[at] | std::uint32_t{v[at + 1]} << 8 | std::uint32_t{v[at + 2]} << 16 | std::uint32_t{v[at + 3]} << 24;
    };
    const auto put = [&v](std::size_t at, std::uint32_t bits) {
        for (std::size_t i = 0; i < 4; ++i)
            v[at + i] = static_cast<std::uint8_t>(bits >> (8 * i));
    };
    if (kind == ItemKind::BehaviorFlags && v.size() == 4)
        put(0, u32(0) & ~program::behavior_flags::ExecutedLastFrame);
    if (kind == ItemKind::Link && v.size() == 10)  // the countdown comes first
        put(2, u32(2) & ~program::link_old_flags::TriggeredThisFrame);
    if (kind == ItemKind::GraphBookkeeping && v.size() >= 8) {
        std::vector<std::uint32_t> delayed(std::min<std::size_t>(u32(0), v.size() / 4 - 2));
        for (std::size_t i = 0; i < delayed.size(); ++i)
            delayed[i] = u32(4 + 4 * i);
        std::sort(delayed.begin(), delayed.end());
        for (std::size_t i = 0; i < delayed.size(); ++i)
            put(4 + 4 * i, delayed[i]);
    }
    return v;
}

namespace {

// Little-endian reader over one item's value; every read fails once past the end.
struct Reader {
    std::span<const std::uint8_t> bytes;
    std::size_t pos = 0;
    bool ok = true;

    std::uint32_t u32() {
        if (bytes.size() - pos < 4) {
            ok = false;
            return 0;
        }
        std::uint32_t v = 0;
        for (int i = 0; i < 4; ++i)
            v |= static_cast<std::uint32_t>(bytes[pos++]) << (8 * i);
        return v;
    }
    std::int16_t i16() {
        if (bytes.size() - pos < 2) {
            ok = false;
            return 0;
        }
        const auto u = static_cast<std::uint16_t>(bytes[pos] | (bytes[pos + 1] << 8));
        pos += 2;
        return static_cast<std::int16_t>(u);
    }
    // Flag bits that must lie inside `mask`.
    std::uint32_t flags(std::uint32_t mask) {
        const std::uint32_t v = u32();
        ok = ok && (v & ~mask) == 0;
        return v;
    }
    bool at_end() const { return ok && pos == bytes.size(); }
};

// The entries a bookkeeping value lists, by their positions in `list`.
template <typename T>
bool entries_at(Reader& r, const std::vector<T>& list, std::vector<T>& out) {
    const std::uint32_t n = r.u32();
    if (!r.ok || n > (r.bytes.size() - r.pos) / 4)
        return false;
    for (std::uint32_t i = 0; i < n; ++i) {
        const std::uint32_t at = r.u32();
        if (at >= list.size())
            return false;
        out.push_back(list[at]);
    }
    return true;
}

}  // namespace

// Each case undoes the matching case of item_value.
bool load_item(const Module& m, Store& store, const ItemRef& item, std::span<const std::uint8_t> value) {
    namespace of = program::object_flags;
    Reader r{value};
    switch (item.kind) {
    case ItemKind::BehaviorFlags: {
        const program::BehaviorId b = m.as_behavior(item.entry);
        if (!store.behavior(b))
            return value.empty();
        const std::uint32_t flags = r.flags(program::behavior_flags::StateMask);
        if (!r.at_end())
            return false;
        store.modify_flags(b, flags, ~flags);
        return true;
    }
    case ItemKind::InputIo:
    case ItemKind::OutputIo: {
        const program::IoId io = m.as_io(item.entry);
        if (!store.io(io))
            return value.empty();
        const std::uint32_t flags = r.flags(of::state_mask(program::Kind::Io));
        if (!r.at_end())
            return false;
        store.set_io(io, flags);
        return true;
    }
    case ItemKind::LocalParam:
    case ItemKind::OutputParam:
    case ItemKind::OperationOutput: {
        const program::ParamId p = m.as_param(item.entry);
        const own::ParamValue* const param = store.param(p);
        if (!param)
            return value.empty();
        const std::uint32_t f = r.flags(of::state_mask(program::Kind::Param));
        if (!r.ok)
            return false;
        param->set_bits(f);
        return store.set_value_raw(p, value.subspan(4));
    }
    case ItemKind::InputParam:
    case ItemKind::TargetParam:
    case ItemKind::OperationInput: {
        const std::uint32_t* s = store.param_in(m.as_param_in(item.entry));
        if (!s)
            return value.empty();
        const std::uint32_t flags = r.flags(of::state_mask(program::Kind::ParamIn));
        if (!r.at_end())
            return false;
        write(s, flags);
        return true;
    }
    case ItemKind::Link: {
        const program::LinkId link = m.as_link(item.entry);
        if (!store.link(link))
            return value.empty();
        LinkState v;
        v.countdown = r.i16();
        v.old_flags = r.u32();
        v.object_flags = r.flags(of::state_mask(program::Kind::Link));
        if (!r.at_end())
            return false;
        store.set_link(link, v);
        return true;
    }
    case ItemKind::GraphBookkeeping: {
        const program::Behavior* b = m.behavior(item.behavior);
        if (!store.behavior(item.behavior) || !b)
            return value.empty();
        std::vector<program::LinkId> delayed;
        std::vector<BehaviorId> stack;
        if (!entries_at(r, b->links, delayed) || !entries_at(r, b->children, stack) || !r.at_end())
            return false;
        store.set_lists(item.behavior, std::move(delayed), std::move(stack));
        return true;
    }
    }
    return false;
}

std::vector<ItemRef> walk(const Module& m, BehaviorId root) {
    std::vector<ItemRef> out;
    if (!m.behavior(root))
        return out;
    std::vector<bool> reached(m.entry_count(), false);
    reached[root.index] = true;
    walk_behavior(m, root, reached, out);
    return out;
}

std::optional<std::vector<Item>> mirror(const Module& m, const Store& store, BehaviorId root) {
    if (!m.behavior(root) || !store.has_script(root))
        return std::nullopt;
    std::vector<Item> items;
    for (const ItemRef& ref : walk(m, root))
        items.push_back({ref.kind, ref.entry, item_value(m, store, ref)});
    return items;
}

}  // namespace reck2::state
