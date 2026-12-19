#include "reck2/state/mirror.hpp"

#include <cstddef>
#include <span>

#include "reck2/program/flags.hpp"

namespace reck2::state {

using program::BehaviorId;
using program::Module;

namespace {

// Walk order of graph-bytecode.md section 8.2. Each behaviour is walked the
// first time it is reached (the root counts as reached): a behaviour can sit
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
            out.push_back({ItemKind::OperationOutput, op_id, id});
            out.push_back({ItemKind::OperationInput, op_id, id});
            out.push_back({ItemKind::OperationInput, op_id, id});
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

// The value of one item. Positions instead of numbers, so the value means the
// same in Ballanced, where objects have CK_IDs instead.
std::vector<std::uint8_t> value_of(const Module& m, const Store& store, const ItemRef& item) {
    std::vector<std::uint8_t> v;
    switch (item.kind) {
    case ItemKind::BehaviorFlags:
        if (const BehaviorState* s = store.behavior(m.as_behavior(item.entry)))
            put_u32(v, s->flags);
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
        const ParamSlot* slot = store.param(p);
        if (!slot)
            break;
        put_u32(v, slot->object_flags);
        const std::span<const std::uint8_t> bytes = *store.value(p);
        v.insert(v.end(), bytes.begin(), bytes.end());
        break;
    }
    case ItemKind::InputParam:
    case ItemKind::TargetParam:
    case ItemKind::OperationInput:
        if (const std::uint32_t* s = store.param_in(m.as_param_in(item.entry)))
            put_u32(v, *s);
        break;
    case ItemKind::Link:
        if (const LinkState* s = store.link(m.as_link(item.entry))) {
            put_i16(v, s->countdown);
            put_u32(v, s->old_flags);
            put_u32(v, s->object_flags);
        }
        break;
    case ItemKind::GraphBookkeeping: {
        const BehaviorState* s = store.behavior(item.behavior);
        const program::Behavior* b = m.behavior(item.behavior);
        if (!s || !b)
            break;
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

}  // namespace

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
    const ScriptState* script = store.script(root);
    const program::Behavior* b = m.behavior(root);
    if (!script || !b || b->structure_version != script->structure_version)
        return std::nullopt;
    std::vector<Item> items;
    for (const ItemRef& ref : walk(m, root))
        items.push_back({ref.kind, ref.entry, value_of(m, store, ref)});
    return items;
}

}  // namespace reck2::state
