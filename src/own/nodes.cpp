#include "reck2/own/nodes.hpp"

#include <algorithm>
#include <cstring>
#include <functional>
#include <iterator>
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
    ChildMasks& m = graph.masks[number / ChildMasks::Children];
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

Nodes::Nodes(const Nodes& o) : slots_(o.slots_) {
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
            to->memory = new_block(NodeRecord::bytes(from.record->shape));
            std::memcpy(to->memory.get(), from.record, NodeRecord::bytes(from.record->shape));
            to->graph = nullptr;
            to->lies_at(reinterpret_cast<NodeRecord*>(to->memory.get()));
            to->rebuild_index();
            s.at = to;
            break;
        }
        case Kind::Io: {
            Port port = *static_cast<const Port*>(s.at);
            port.wide = nullptr;
            port.word = port.alone ? words_.add(*port.word) : nullptr;
            s.at = ports_.add(port);
            break;
        }
        case Kind::Link: {
            Arc arc = *static_cast<const Arc*>(s.at);
            arc.graph = nullptr;
            arc.down = arc.alone ? countdowns_.add(*arc.down) : nullptr;
            s.at = arcs_.add(arc);
            break;
        }
        case Kind::ParamIn: s.at = words_.add(*static_cast<const std::uint32_t*>(s.at)); break;
        case Kind::Param: {
            const auto& from = *static_cast<const ParamValue*>(s.at);
            ParamValue* const to = values_.add();
            to->assign(from.bytes());
            to->bits = from.bits;
            s.at = to;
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
    s = {*m.kind(entry), entry.generation, nullptr};
    ++places_;
    loose_ += s.kind == Kind::Param;
    switch (s.kind) {
    case Kind::Behavior: {
        Node& node = *nodes_.add();
        node.id = m.as_behavior(entry);
        NodeShape shape;
        shape.masks = shape_of(*m.behavior(node.id)).masks;
        node.memory = new_block(NodeRecord::bytes(shape));
        node.lies_at(init_record(node.memory.get(), shape));
        if (shape.masks > 1)
            node.rebuild_index();
        s.at = &node;
        break;
    }
    case Kind::Io: s.at = ports_.add({words_.add(), m.as_io(entry), true}); break;
    case Kind::Link: s.at = arcs_.add({countdowns_.add(), m.as_link(entry), true}); break;
    case Kind::ParamIn: s.at = words_.add(); break;
    case Kind::Param:
        s.at = values_.add();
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
        node->lies_at(&gone_);
        break;
    }
    case Kind::Io: {
        auto* const port = static_cast<Port*>(s.at);
        if (port->alone)
            words_.remove(port->word);
        ports_.remove(port);
        port->word = &gone_port_;
        break;
    }
    case Kind::Link: {
        auto* const arc = static_cast<Arc*>(s.at);
        if (arc->alone)
            countdowns_.remove(arc->down);
        arcs_.remove(arc);
        arc->down = &gone_countdown_;
        break;
    }
    case Kind::ParamIn: words_.remove(static_cast<std::uint32_t*>(s.at)); break;
    case Kind::Param: {
        auto* const v = static_cast<ParamValue*>(s.at);
        write(*v);  // its place is filled
        value_changed({static_cast<std::uint32_t>(&s - slots_.data()), s.generation});
        values_.remove(v);
        break;
    }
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
void Nodes::put(T& entry, StateAt<Word> T::*where, program::Pool<Word>& own, Word* place) {
    Word* const to = place ? place : own.add();
    *to = *static_cast<Word*>(entry.*where);
    if (entry.alone)
        own.remove(entry.*where);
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
            put(*p, &Port::word, words_, static_cast<std::uint32_t*>(nullptr));
    for (const program::LinkId id : node.links)
        if (Arc* const a = kept(id); a && node.place(a->down) != program::NoIndex)
            put(*a, &Arc::down, countdowns_, static_cast<Countdown*>(nullptr));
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
    ++places_;
    let_go(*node);
    Node before = std::move(*node);  // keeps its record alive
    node->stack = std::move(before.stack);
    const NodeShape shape = shape_of(*b);
    node->memory = new_block(NodeRecord::bytes(shape));
    node->lies_at(init_record(node->memory.get(), shape));
    node->record->flags = before.record->flags;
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
            put(*p, &Port::word, words_, node->port(i));
            if (shape.inputs > SparseSet::Width || shape.outputs > SparseSet::Width) {
                p->wide = node;
                node->port_changed(static_cast<std::uint32_t>(i), *p->word != 0);
            }
        }
    for (std::size_t i = 0; i < node->links.size(); ++i)
        if (Arc* const a = kept(node->links[i]); a && node->place(a->down) == program::NoIndex) {
            put(*a, &Arc::down, countdowns_, node->countdown(i));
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
    ParamValue& v = *value(id);
    v.kind = kind;
    ++places_;
    value_changed(id);
    loose_ += v.size == 0;
    const bool fixed_size = kind == ValueKind::Fixed;
    const std::shared_ptr<ValueArena> to = fixed_size ? arena_ : nullptr;
    if (static_cast<bool>(v.arena) == fixed_size && v.size != 0)
        return;
    v.arena = to;
    if (v.size == 0)
        return;
    const auto from = std::exchange(v.data_, {});  // it had bytes before anybody knew its type
    v.size = 0;
    v.assign({from.get(), from.get_deleter().bytes});
    write(v);
    moved_.push_back(id);
    tell();
}

void Nodes::resize(program::ParamId id, std::int32_t bytes) {
    ParamValue& v = *value(id);
    if (bytes == v.size)
        return;
    if (v.kind == ValueKind::Fixed) {
        ++places_;
        loose_ += v.size == 0;
        value_changed(id);
    }
    write(v);  // the place it leaves, and the one it gets
    v.resize(bytes);
    write(v);
    moved_.push_back(id);
    tell();
}

void Nodes::assign(program::ParamId id, std::span<const std::uint8_t> bytes) {
    resize(id, static_cast<std::int32_t>(bytes.size()));
    std::ranges::copy(bytes, write(id));
}

Nodes::FileValues::FileValues(Nodes& nodes)
    : nodes_(nodes), outer_(std::exchange(nodes.arena_, std::make_shared<ValueArena>())) {}

Nodes::FileValues::~FileValues() {
    nodes_.arena_ = std::move(outer_);
}

Block Nodes::pack(std::span<const Placed> records, std::size_t bytes) {
    ++places_;
    Block block = new_block(bytes);
    for (const auto& [node, at] : records) {
        const Block old = std::exchange(node->memory, block);
        NodeRecord* const from = node->record;
        std::memcpy(block.get() + at, from, NodeRecord::bytes(from->shape));
        node->lies_at(reinterpret_cast<NodeRecord*>(block.get() + at));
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

// ---- who writes

Node* Nodes::write(program::BehaviorId id) {
    Node* const node = kept(id);
    if (node) {
        marks_.add(node->record, NodeRecord::bytes(node->record->shape));
        marks_.add(node->bits.active.word, sizeof(ChildMasks));
    }
    return node;
}

Port* Nodes::write(program::IoId id) {
    Port* const port = kept(id);
    if (port)
        marks_.add(port->word, sizeof(std::uint32_t));
    return port;
}

Arc* Nodes::write(program::LinkId id) {
    Arc* const arc = kept(id);
    if (arc)
        marks_.add(arc->down, sizeof(Countdown));
    return arc;
}

void Nodes::open(const Module& m, Node& script) {
    script.opened = marks_.cleared();
    if (!script.reach)
        script.reach = std::make_unique<Reach>();
    Reach& reach = *script.reach;
    if (reach.edits != m.edits() || reach.places != script_places()) {
        find_reach(m, script.id, reach);
        reach.edits = m.edits();
        reach.places = script_places();
    }
    if (reach.all)
        marks_.add_all();
    else
        marks_.add(reach.memory, reach.objects);
}

void Nodes::find_reach(const Module& m, program::BehaviorId root, Reach& to) const {
    to.all = false;
    to.memory.clear();
    to.objects.clear();
    const auto add = [&](const void* at, std::size_t bytes) {
        Marks::places(at, bytes, [&to](Marks::Place p) { to.memory.push_back(p); });
    };
    std::vector<program::ParamId> values;
    const auto read = [&](program::ParamInId id) {
        const program::ParamIn* in = m.param_in(id);
        for (std::size_t steps = 0; in && in->is_shared() && steps < slots_.size(); ++steps)
            in = m.param_in(m.as_param_in(in->source));
        if (in)
            values.push_back(m.as_param(in->source));
    };
    const Block* last = nullptr;
    std::vector<program::BehaviorId> behaviors{root};
    for (std::size_t i = 0; i < behaviors.size() && !to.all; ++i) {
        const program::Behavior& b = *m.behavior(behaviors[i]);
        const Node* const node = find(behaviors[i]);
        if (!node) {
            to.all = true;
            break;
        }
        if (!last || *last != node->memory)
            add(node->memory.get(), block_bytes(node->memory));
        last = &node->memory;
        add(node->bits.active.word, sizeof(ChildMasks));
        for (const auto* const ports : {&b.inputs, &b.outputs})
            for (const program::IoId id : *ports)
                if (const Port* const port = find(id); port && port->alone)
                    add(port->word, sizeof *port->word);
        for (const program::LinkId id : b.links) {
            if (const Arc* const arc = find(id); arc && arc->alone)
                add(arc->down, sizeof *arc->down);
            const program::Link* const link = m.link(id);
            const program::Io* const end = link ? m.io(link->end) : nullptr;
            to.all |= end && end->owner && end->owner != behaviors[i] && m.behavior(end->owner) &&
                      m.behavior(end->owner)->parent != behaviors[i];
        }
        for (const program::BehaviorId id : b.children)
            if (const program::Behavior* const child = m.behavior(id)) {
                to.all |= child->parent != behaviors[i];
                behaviors.push_back(id);
            }
        values.insert(values.end(), b.output_params.begin(), b.output_params.end());
        values.insert(values.end(), b.local_params.begin(), b.local_params.end());
        for (const program::ParamInId id : b.input_params)
            read(id);
        read(b.target);
        for (const program::OperationId id : b.operations)
            if (const program::Operation* const o = m.operation(id)) {
                values.push_back(o->out);
                read(o->in1);
                read(o->in2);
            }
    }
    for (std::size_t i = 0; i < values.size() && !to.all; ++i) {
        const program::Param* const p = m.param(values[i]);
        const ParamValue* const v = value(values[i]);
        if (!p || !v)
            continue;
        to.all |= !p->owner;
        if (v->kind == ValueKind::Fixed)
            add(v->data(), static_cast<std::size_t>(v->size));
        else if (v->kind == ValueKind::Address)  // a plain buffer; a string is marked when its address is given away
            to.objects.push_back(Marks::object_place(v));
        values.insert(values.end(), p->destinations.begin(), p->destinations.end());
    }
    for (std::vector<Marks::Place>* const list : {&to.memory, &to.objects}) {  // each word once
        std::ranges::sort(*list, {}, &Marks::Place::word);
        std::vector<Marks::Place> once;
        for (const Marks::Place& p : *list)
            if (!once.empty() && once.back().word == p.word)
                once.back().bits |= p.bits;
            else
                once.push_back(p);
        *list = std::move(once);
    }
}

void Nodes::tell() {
    if (!moved_.empty())
        for (Follower* const f : followers_)
            f->moved(moved_);
    moved_.clear();
}

}  // namespace reck2::own
