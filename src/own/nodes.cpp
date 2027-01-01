#include "reck2/own/nodes.hpp"

#include <algorithm>
#include <cstring>
#include <functional>
#include <iterator>
#include <stdexcept>
#include <utility>

namespace reck2::own {

using program::Kind;
using program::Module;
using program::Ref;

namespace {

// Printed code and bodies need no question whether a graph has masks: one without children has them too.
NodeShape shape_of(const program::Behavior& b) {
    const std::size_t masks = (b.children.size() + ChildMasks::Children - 1) / ChildMasks::Children;
    return {static_cast<std::uint32_t>(b.inputs.size()), static_cast<std::uint32_t>(b.outputs.size()),
            static_cast<std::uint32_t>(b.links.size()),
            static_cast<std::uint32_t>(std::max<std::size_t>(masks, b.kind == program::BehaviorKind::Graph ? 1 : 0))};
}

// The bits of a child are at its number in the masks of `graph` from now on, whatever they are there.
void point(Node& child, Node& graph, std::size_t number) {
    const ChildMasks& m = graph.masks[number / ChildMasks::Children];
    const std::uint64_t mask = std::uint64_t{1} << number % ChildMasks::Children;
    child.graph = &graph;
    child.bits = RunBits{{&m.active, mask}, {&m.waiting, mask}, graph.record->shape.masks > 1 ? &graph : nullptr};
}

// ... and are what they were at the last place, which has none of it any more. No graph: in its own flags.
void move(Node& child, Node* graph, std::size_t number) {
    const std::uint32_t was = child.bits.flags();
    child.bits.set(RunBits::Flags, false);
    child.graph = nullptr;
    child.lies_at(child.record);
    if (graph)
        point(child, *graph, number);
    child.bits.set(was, true);
}

// Number `n` of the words from `first` on is `at`; NoIndex: it is none of them.
template <typename Word>
std::uint32_t number(const Word* at, const Word* first, std::uint32_t count) {
    const std::less<> before;
    return !before(at, first) && before(at, first + count) ? static_cast<std::uint32_t>(at - first) : program::NoIndex;
}

}  // namespace

std::uint32_t RunBits::word_number() const {
    // A child's active word is the first member of its pair. Packing rebinds both pointers.
    static_assert(offsetof(ChildMasks, active) == 0);
    return wide ? static_cast<std::uint32_t>(reinterpret_cast<const ChildMasks*>(active.word) - wide->masks) : 0;
}

void RunBits::summarize(const Bit& bit) const {
    auto& summary = &bit == &active ? wide->index->active : wide->index->waiting;
    summary.set(word_number(), *bit.word != 0);
}

std::uint32_t Node::place(const std::uint32_t* port) const {
    return number(port, this->port(0), record->shape.inputs + record->shape.outputs);
}

std::uint32_t Node::place(const Countdown* countdown) const {
    return number(countdown, this->countdown(0), record->shape.links);
}

void Node::port_changed(std::uint32_t n, bool on) const {
    const auto& shape = record->shape;
    if (n < shape.inputs) {
        if (shape.inputs > SparseSet::Width)
            index->inputs.set(n, on);
    } else if (shape.outputs > SparseSet::Width && n - shape.inputs < shape.outputs) {
        index->outputs.set(n - shape.inputs, on);
    }
}

void Node::track_delays() {
    if (!index)
        index = std::make_unique<NodeIndex>();
    index->tracks_delays = true;
    index->delayed = SparseSet(record->shape.links);
    for (std::uint32_t i = 0; i < record->shape.links; ++i)
        if (countdown(i)->waiting)
            index->delayed.set(i, true);
}

// Whether a list of the record can need more than one word. An index of delays follows the links.
static bool wide(const NodeShape& s) {
    return s.masks > 1 || s.inputs > SparseSet::Width || s.outputs > SparseSet::Width || s.links > SparseSet::Width;
}

void Node::rebuild_index() {
    const auto& s = record->shape;
    if (s.masks <= 1 && s.inputs <= SparseSet::Width && s.outputs <= SparseSet::Width && !index)
        return;
    if (!index)
        index = std::make_unique<NodeIndex>();
    if (s.masks > 1) {
        index->active = SparseSet(s.masks);
        index->waiting = SparseSet(s.masks);
        for (std::uint32_t w = 0; w < s.masks; ++w) {
            index->active.set(w, masks[w].active != 0);
            index->waiting.set(w, masks[w].waiting != 0);
        }
    }
    const auto open_ports = [](SparseSet& set, const std::uint32_t* words, std::uint32_t count) {
        if (count > SparseSet::Width) {
            set = SparseSet(count);
            for (std::uint32_t i = 0; i < count; ++i)
                if (words[i])
                    set.set(i, true);
        }
    };
    open_ports(index->inputs, record->inputs(), s.inputs);
    open_ports(index->outputs, record->outputs(), s.outputs);
    if (index->tracks_delays)
        track_delays();
}

// Only a wide record ever gets an index, and it gets another shape only where `script_places` tells.
void Nodes::rebuild_indexes() {
    if (listed_ != script_places()) {
        wide_.clear();
        for (const Slot& s : slots_)
            if (s.generation && s.kind == Kind::Behavior)
                if (auto* node = static_cast<Node*>(s.at); node->index || wide(node->record->shape))
                    wide_.push_back(node);
        listed_ = script_places();
    }
    for (Node* const node : wide_)
        if (node->index)
            node->rebuild_index();
}

// ---- where the state lies

namespace {

struct ReleaseBlock {
    state::Heap* heap;
    std::size_t bytes;
    void operator()(const std::byte* at) const { heap->remove(at, bytes); }
};

}  // namespace

// Its ports, countdowns and masks are written by their own addresses.
Block Nodes::new_block(std::size_t bytes) {
    if (bytes > state::Heap::Most)
        throw std::length_error("a script's record is larger than the memory of the state can mark");
    return Block(static_cast<const std::byte*>(records_.add(bytes)), ReleaseBlock{&records_, bytes});
}

template <typename Word>
const Word* Nodes::new_word(Word word) {
    const auto* const at = static_cast<const Word*>(records_.add(sizeof(Word)));
    state::write(at, word);
    return at;
}

void Nodes::new_record(Node& node, const NodeShape& shape) {
    const std::size_t bytes = NodeRecord::bytes(shape);
    node.memory = new_block(bytes);
    node.lies_at(init_record(node.memory.get(), shape));
}

const ParamValue* Nodes::new_value(ValueKind kind) {
    const auto* const value = static_cast<const ParamValue*>(heap_of_values(kind).add(sizeof(ParamValue)));
    value->set_kind(kind);
    return value;
}

// Of another size than it has: new bytes, all zero.
void Nodes::new_bytes(const ParamValue& value, std::int32_t size) {
    state::Heap& heap = heap_of_bytes(value.kind());
    if (value.at)
        heap.remove(value.at, static_cast<std::size_t>(value.size));
    const auto* const at = size > 0 ? static_cast<const std::uint8_t*>(heap.add(static_cast<std::size_t>(size))) : nullptr;
    state::write(&value.at, at);
    state::write(&value.size, size);
}

void Nodes::remove_value(const ParamValue* value) {
    new_bytes(*value, 0);
    heap_of_values(value->kind()).remove(value, sizeof(ParamValue));
}

Nodes::Nodes()
    : gone_(init_record(records_.add(sizeof(NodeRecord)), {})), gone_port_(new_word(std::uint32_t{0})),
      gone_countdown_(new_word(Countdown{})) {}

Nodes::Nodes(const Nodes& o) : Nodes() {
    slots_ = o.slots_;
    for (Slot& s : slots_) {
        if (s.generation == 0)
            continue;
        switch (s.kind) {
        case Kind::Behavior: {
            const auto& from = *static_cast<const Node*>(s.at);
            Node* const to = nodes_.add();
            to->id = from.id;
            to->stack = from.stack;
            to->ports = from.ports;
            to->links = from.links;
            to->children = from.children;
            const std::size_t bytes = NodeRecord::bytes(from.record->shape);
            to->memory = new_block(bytes);
            state::write(to->memory.get(), from.record, bytes);
            to->graph = nullptr;
            to->lies_at(reinterpret_cast<const NodeRecord*>(to->memory.get()));
            to->rebuild_index();
            s.at = to;
            break;
        }
        case Kind::Io: {
            Port port = *static_cast<const Port*>(s.at);
            port.wide = nullptr;
            port.word = port.alone ? new_word(*port.word) : nullptr;
            s.at = ports_.add(port);
            break;
        }
        case Kind::Link: {
            Arc arc = *static_cast<const Arc*>(s.at);
            arc.graph = nullptr;
            arc.down = arc.alone ? new_word(*arc.down) : nullptr;
            s.at = arcs_.add(arc);
            break;
        }
        case Kind::ParamIn: s.state = new_word(*static_cast<const std::uint32_t*>(s.state)); break;
        case Kind::Param: {
            const auto& from = *static_cast<const ParamValue*>(s.state);
            const ParamValue* const to = new_value(from.kind());
            new_bytes(*to, from.size);
            to->write(from.at);
            to->set_bits(from.bits());
            s.state = to;
            break;
        }
        case Kind::Operation:
        case Kind::Prototype: break;
        }
    }
    // The ports, links and children that have their state in another's record.
    for (const Slot& s : slots_) {
        if (s.generation == 0 || s.kind != Kind::Behavior)
            continue;
        auto& to = *static_cast<Node*>(s.at);
        const Node& from = *o.find(to.id);
        for (std::size_t i = 0; i < to.children.size(); ++i)
            if (const Node* const child = o.find(to.children[i]); child && child->graph == &from)
                point(*kept(to.children[i]), to, i);
        for (std::size_t i = 0; i < to.ports.size(); ++i)
            if (o.port(to.ports[i]) == from.port(i))
                if (Port* const p = kept(to.ports[i])) {
                    p->word = to.port(i);
                    p->wide = to.index ? &to : nullptr;
                }
        for (std::size_t i = 0; i < to.links.size(); ++i)
            if (o.countdown(to.links[i]) == from.countdown(i))
                if (Arc* const a = kept(to.links[i])) {
                    a->down = to.countdown(i);
                    a->graph = &to;
                }
    }
}

void Nodes::add(const Module& m, Ref entry) {
    if (entry.index >= slots_.size())
        slots_.resize(m.entry_count());
    Slot& s = slots_[entry.index];
    drop(s);
    s = {*m.kind(entry), false, false, entry.generation, {nullptr}};
    ++places_;
    loose_ += s.kind == Kind::Param;
    switch (s.kind) {
    case Kind::Behavior: {
        Node& node = *nodes_.add();
        node.id = m.as_behavior(entry);
        NodeShape shape;
        shape.masks = shape_of(*m.behavior(node.id)).masks;
        new_record(node, shape);
        if (shape.masks > 1)
            node.rebuild_index();
        s.at = &node;
        break;
    }
    case Kind::Io: s.at = ports_.add({new_word(std::uint32_t{0}), m.as_io(entry), true}); break;
    case Kind::Link: s.at = arcs_.add({new_word(Countdown{}), m.as_link(entry), true}); break;
    case Kind::ParamIn: s.state = new_word(std::uint32_t{0}); break;
    case Kind::Param:
        s.state = new_value(ValueKind::Sized);
        value_changed(entry);
        break;
    case Kind::Operation: break;
    case Kind::Prototype: s = {}; break;
    }
}

// Ends the state in a slot; what lies in the record of a behavior that goes gets a place of its own.
void Nodes::drop(Slot& s, bool loose) {
    if (s.generation == 0)
        return;
    ++places_;
    loose_ += loose;
    switch (s.kind) {
    case Kind::Behavior: {
        auto* const node = static_cast<Node*>(s.at);
        leave(*node);
        let_go(*node);
        if (Node* const graph = node->graph) {
            move(*node, nullptr, 0);
            auto& children = graph->children;
            const auto at = children.erase(std::ranges::find(children, node->id));
            for (auto i = static_cast<std::size_t>(at - children.begin()); i < children.size(); ++i)  // one place down
                if (Node* const child = kept(children[i]); child && child->graph == graph)
                    move(*child, graph, i);
        }
        nodes_.remove(node);
        node->lies_at(gone_);
        break;
    }
    case Kind::Io: {
        auto* const port = static_cast<Port*>(s.at);
        if (port->alone)
            remove_word(port->word);
        ports_.remove(port);
        port->word = gone_port_;
        break;
    }
    case Kind::Link: {
        auto* const arc = static_cast<Arc*>(s.at);
        if (arc->alone)
            remove_word(arc->down);
        arcs_.remove(arc);
        arc->down = gone_countdown_;
        break;
    }
    case Kind::ParamIn: remove_word(static_cast<const std::uint32_t*>(s.state)); break;
    case Kind::Param:
        value_changed({static_cast<std::uint32_t>(&s - slots_.data()), s.generation});
        remove_value(static_cast<const ParamValue*>(s.state));
        break;
    case Kind::Operation:
    case Kind::Prototype: break;
    }
    s = {};
}

void Nodes::remove(Ref entry, bool loose) {
    if (has(entry))
        drop(slots_[entry.index], loose);
    tell();
}

// Moves the state of a port or a link to `place`; nullptr: one of its own.
template <typename T, typename Word>
void Nodes::put(T& entry, const Word* T::*where, const Word* place) {
    const Word* const to = place ? place : new_word(Word{});
    state::write(to, *(entry.*where));
    if (entry.alone)
        remove_word(entry.*where);
    entry.*where = to;
    entry.alone = !place;
    if constexpr (std::is_same_v<T, Port>)
        entry.wide = nullptr;
    else
        entry.graph = nullptr;
    moved_.push_back(entry.id);
}

// What lies in the record of `node` and no list of it has any more.
void Nodes::leave(const Node& node) {
    for (const program::IoId id : node.ports)
        if (Port* const p = kept(id); p && node.place(p->word) != program::NoIndex)
            put(*p, &Port::word, static_cast<const std::uint32_t*>(nullptr));
    for (const program::LinkId id : node.links)
        if (Arc* const a = kept(id); a && node.place(a->down) != program::NoIndex)
            put(*a, &Arc::down, static_cast<const Countdown*>(nullptr));
}

// The children of `graph` have their bits where its list says; one that another list has stays there.
void Nodes::number(Node& graph) {
    let_go(graph);
    for (std::size_t i = 0; i < graph.children.size(); ++i)
        if (Node* const child = kept(graph.children[i]); child && !child->graph)
            move(*child, &graph, i);
}

void Nodes::let_go(Node& graph) {
    for (const program::BehaviorId id : graph.children)
        if (Node* const child = kept(id); child && child->graph == &graph)
            move(*child, nullptr, 0);
}

std::vector<program::BehaviorId> Nodes::live(const std::vector<program::BehaviorId>& children) const {
    std::vector<program::BehaviorId> list;
    list.reserve(children.size());
    std::ranges::copy_if(children, std::back_inserter(list), [this](program::BehaviorId id) { return find(id) != nullptr; });
    return list;
}

bool Nodes::lists(const Node& node, const program::Behavior& b) const {
    const auto outputs = node.ports.begin() + node.record->shape.inputs;
    return node.record->shape == shape_of(b) && node.children == live(b.children) &&
           std::equal(node.ports.begin(), outputs, b.inputs.begin(), b.inputs.end()) &&
           std::equal(outputs, node.ports.end(), b.outputs.begin(), b.outputs.end()) && node.links == b.links;
}

void Nodes::level(const Module& m, program::BehaviorId id) {
    const program::Behavior* const b = m.behavior(id);
    Node* const node = kept(id);
    if (!b || !node || lists(*node, *b))
        return;
    const NodeShape shape = shape_of(*b);
    Block memory = new_block(NodeRecord::bytes(shape));  // if it throws, nothing has changed
    ++places_;
    let_go(*node);
    Node before = std::move(*node);  // keeps its record alive
    node->stack = std::move(before.stack);
    node->memory = std::move(memory);
    node->lies_at(init_record(node->memory.get(), shape));
    state::write(&node->record->flags, before.record->flags);
    node->ports.reserve(b->inputs.size() + b->outputs.size());
    node->ports = b->inputs;
    node->ports.insert(node->ports.end(), b->outputs.begin(), b->outputs.end());
    node->links = b->links;
    node->children = live(b->children);
    for (const program::BehaviorId child : node->children)
        if (const program::Behavior* const c = m.behavior(child); c && c->parent == id)
            move(*kept(child), nullptr, 0);
    node->rebuild_index();
    number(*node);
    for (std::size_t i = 0; i < node->ports.size(); ++i)
        if (Port* const p = kept(node->ports[i]); p && node->place(p->word) == program::NoIndex) {
            put(*p, &Port::word, node->port(i));
            if (shape.inputs > SparseSet::Width || shape.outputs > SparseSet::Width) {
                p->wide = node;
                node->port_changed(static_cast<std::uint32_t>(i), *p->word != 0);
            }
        }
    for (std::size_t i = 0; i < node->links.size(); ++i)
        if (Arc* const a = kept(node->links[i]); a && node->place(a->down) == program::NoIndex) {
            put(*a, &Arc::down, node->countdown(i));
            a->graph = node;
        }
    leave(before);
    moved_.push_back(id);
    tell();
}

std::vector<Ref> Nodes::level(const Module& m) {
    slots_.resize(m.entry_count());
    std::vector<Ref> fresh;
    for (std::uint32_t i = 0; i < m.entry_count(); ++i) {
        const Ref e = m.entry(i);
        const std::uint32_t generation = m.kind(e).value_or(Kind::Prototype) == Kind::Prototype ? 0 : e.generation;
        if (slots_[i].generation == generation)
            continue;
        drop(slots_[i]);
        if (generation != 0)
            fresh.push_back(e);
    }
    for (const Ref e : fresh)
        add(m, e);
    for (std::uint32_t i = 0; i < m.entry_count(); ++i)
        level(m, m.as_behavior(m.entry(i)));
    tell();
    return fresh;
}

void Nodes::settle(program::ParamId id, ValueKind kind) {
    const ParamValue& was = *value(id);
    ++places_;
    value_changed(id);
    loose_ += was.size == 0;
    if (was.kind() == kind)
        return;
    if (&heap_of_values(was.kind()) == &heap_of_values(kind)) {
        const std::uint8_t* const old = was.at;
        const auto bytes = static_cast<std::size_t>(was.size);
        state::Heap& from = heap_of_bytes(was.kind());
        was.set_kind(kind);
        if (bytes == 0)
            return;
        // It had some before anybody knew its type.
        state::write(&was.at, static_cast<const std::uint8_t*>(heap_of_bytes(kind).add(bytes)));
        was.write(old);
        from.remove(old, bytes);
        moved_.push_back(id);
        tell();
        return;
    }
    const ParamValue& now = *new_value(kind);
    now.set_bits(was.bits());
    new_bytes(now, was.size);
    now.write(was.at);
    remove_value(&was);
    place(id, now);
}

void Nodes::place(program::ParamId id, const ParamValue& value) {
    slots_[id.index].state = &value;
    moved_.push_back(id);
    tell();
}

void Nodes::resize(program::ParamId id, std::int32_t bytes) {
    const ParamValue& v = *value(id);
    if (bytes == v.size)
        return;
    if (v.kind() == ValueKind::Fixed) {
        ++places_;
        loose_ += v.size == 0;
        value_changed(id);
    }
    new_bytes(v, bytes);
    moved_.push_back(id);
    tell();
}

void Nodes::assign(program::ParamId id, std::span<const std::uint8_t> bytes) {
    resize(id, static_cast<std::int32_t>(bytes.size()));
    value(id)->write(bytes.data());
}

Block Nodes::pack(std::span<const Placed> records, std::size_t bytes) {
    ++places_;
    Block block = new_block(bytes);
    for (const auto& [node, at] : records) {
        const Block old = std::exchange(node->memory, block);
        const NodeRecord* const from = node->record;
        const std::size_t size = NodeRecord::bytes(from->shape);
        state::write(block.get() + at, from, size);
        node->lies_at(reinterpret_cast<const NodeRecord*>(block.get() + at));
        for (std::size_t i = 0; i < node->children.size(); ++i)
            if (Node* const child = kept(node->children[i]); child && child->graph == node)
                point(*child, *node, i);
        for (std::size_t i = 0; i < node->ports.size(); ++i)
            if (Port* const p = kept(node->ports[i]); p && p->word == from->inputs() + i) {
                p->word = node->port(i);
                moved_.push_back(p->id);
            }
        for (std::size_t i = 0; i < node->links.size(); ++i)
            if (Arc* const a = kept(node->links[i]); a && a->down == from->countdowns() + i) {
                a->down = node->countdown(i);
                moved_.push_back(a->id);
            }
        moved_.push_back(node->id);
    }
    tell();
    return block;
}

void Nodes::value_changed(Ref id) {
    constexpr std::size_t Most = 8192;
    if (changed_values_.size() == Most) {
        forgotten_ += Most / 2;
        changed_values_.erase(changed_values_.begin(), changed_values_.begin() + Most / 2);
    }
    changed_values_.push_back({id.index, id.generation});
}

std::optional<std::span<const program::ParamId>> Nodes::value_changes(std::uint64_t since) const {
    if (since < forgotten_)
        return {};
    return std::span(changed_values_).subspan(static_cast<std::size_t>(since - forgotten_));
}

// ---- what a block can write

void Nodes::mark_reach(const Module& m, Node& block) {
    if (!block.reach)
        block.reach = std::make_unique<Reach>();
    Reach& reach = *block.reach;
    if (reach.edits != m.edits() || reach.places != script_places()) {
        find_reach(m, block.id, reach);
        reach.edits = m.edits();
        reach.places = script_places();
    }
    for (const ParamValue* const v : reach.values)
        if (v->at && !no_reach_)
            state::mark(v->at, static_cast<std::size_t>(v->size));
    reach.marked = cleared_;
}

void Nodes::find_reach(const Module& m, program::BehaviorId id, Reach& to) const {
    to.values.clear();
    const program::Behavior* const b = m.behavior(id);
    if (!b)
        return;
    std::vector<program::ParamId> ids(b->output_params);
    ids.insert(ids.end(), b->local_params.begin(), b->local_params.end());
    const auto read = [&](program::ParamInId from) {
        const program::ParamIn* in = m.param_in(from);
        for (std::size_t steps = 0; in && in->is_shared() && steps < slots_.size(); ++steps)
            in = m.param_in(m.as_param_in(in->source));
        if (in)
            ids.push_back(m.as_param(in->source));
    };
    for (const program::ParamInId in : b->input_params)
        read(in);
    read(b->target);
    for (std::size_t i = 0; i < ids.size(); ++i) {
        const program::Param* const p = m.param(ids[i]);
        if (const ParamValue* const v = value(ids[i]); p && v && std::ranges::find(to.values, v) == to.values.end()) {
            to.values.push_back(v);
            ids.insert(ids.end(), p->destinations.begin(), p->destinations.end());
        }
    }
}

void Nodes::tell() {
    if (!moved_.empty())
        for (Follower* const f : followers_)
            f->moved(moved_);
    moved_.clear();
}

}  // namespace reck2::own
