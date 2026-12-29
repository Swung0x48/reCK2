#include "reck2/own/own_host.hpp"

#include <algorithm>
#include <bit>
#include <memory>
#include <utility>

#include "reck2/lean/signature.hpp"

namespace reck2::own {

using program::Module;

template <typename State, typename Id>
std::vector<State*> OwnGraph::all(const std::vector<Id>& ids) const {
    std::vector<State*> list;
    list.reserve(ids.size());
    for (const Id id : ids)
        if (State* const s = nodes_.find(id))
            list.push_back(s);
    return list;
}

bool OwnGraph::is_graph(const Behavior& b) const {
    const program::Behavior* const p = m_.behavior(b.id);
    return p && (p->flags & program::behavior_flags::UseFunction) == 0 && p->kind == program::BehaviorKind::Graph;
}

std::int32_t OwnGraph::priority(const Behavior& b) const {
    const program::Behavior* const p = m_.behavior(b.id);
    return p ? p->priority : 0;
}

// One the block's row knows has its name, like a function that a callback installed; any other is opaque.
lean::Source::Function OwnGraph::stand_in(const program::Behavior& b, std::uint32_t number) const {
    const char* const name = names_->function_name(number);
    const program::Prototype* const kind = m_.prototype(b.prototype);
    const lean::BlockRow* const row = name && kind ? lean::block_row(kind->guid, kind->version) : nullptr;
    return row && lean::holds_for(*row, name) ? lean::Source::Function{row->guid, row->version, name, 0}
                                              : lean::Source::Function{{}, 0, {}, number};
}

// A graph flagged USEFUNCTION has no function: CK looks for it in its block data, which a graph does not have.
lean::Source::Function OwnGraph::function(const Behavior& b) const {
    const program::Behavior* const p = m_.behavior(b.id);
    if (!p || p->kind != program::BehaviorKind::Function || (p->flags & program::behavior_flags::UseFunction) == 0)
        return {};
    if (const std::uint32_t number = names_ ? names_->stand_in(b.id) : 0; number != 0)
        return stand_in(*p, number);
    if (const std::uint32_t number = p->function.host; number != 0) {
        const char* const name = names_ ? names_->function_name(number) : nullptr;
        const lean::BlockRow* const row = lean::signature_of(m_, b.id, name);
        return row ? lean::Source::Function{row->guid, row->version, name, 0}
                   : lean::Source::Function{{}, 0, {}, number};
    }
    const program::Prototype* const proto = m_.prototype(p->function.prototype);
    return proto ? lean::Source::Function{proto->guid, proto->version, {}, 0} : lean::Source::Function{};
}

std::vector<Node*> OwnGraph::children(const Behavior& b) const {
    const program::Behavior* const p = m_.behavior(b.id);
    return p ? all<Node>(p->children) : std::vector<Node*>{};
}

std::vector<Arc*> OwnGraph::links(const Behavior& b) const {
    const program::Behavior* const p = m_.behavior(b.id);
    return p ? all<Arc>(p->links) : std::vector<Arc*>{};
}

std::vector<Port*> OwnGraph::outputs(const Behavior& b) const {
    const program::Behavior* const p = m_.behavior(b.id);
    return p ? all<Port>(p->outputs) : std::vector<Port*>{};
}

std::vector<Arc*> OwnGraph::links(const Io& io) const {
    const program::Io* const p = m_.io(io.id);
    return p ? all<Arc>(p->links) : std::vector<Arc*>{};
}

Node* OwnGraph::owner(const Io& io) const {
    const program::Io* const p = m_.io(io.id);
    return p ? nodes_.find(p->owner) : nullptr;
}

bool OwnGraph::is_input(const Io& io) const {
    namespace of = program::object_flags;
    const program::Io* const p = m_.io(io.id);
    return p && (p->object_flags & of::IoTypeMask) == of::IoIn;
}

Port* OwnGraph::start(const Link& l) const {
    const program::Link* const p = m_.link(l.id);
    return p ? nodes_.find(p->start) : nullptr;
}

Port* OwnGraph::end(const Link& l) const {
    const program::Link* const p = m_.link(l.id);
    return p ? nodes_.find(p->end) : nullptr;
}

std::int16_t OwnGraph::delay(const Link& l) const {
    const program::Link* const p = m_.link(l.id);
    return p ? p->initial_delay : std::int16_t{0};
}

OwnReading read(const Module& m, const Nodes& nodes, Node& graph, std::span<Node* const> queued,
                lean::Options options) {
    options.owned = true;
    OwnGraph host(m, nodes);
    return lean::Reader<OwnGraph>::read(host, graph, queued, options);
}

// The delayed branch of a link that fires (ck-scheduling.md 2.6): one that is counting down goes on.
void OwnHost::queue_link(const Behavior&, Link& l) const {
    if (l.down->left == 0)
        l.down->left = delay(l);
    if (!l.down->waiting)
        l.wait(true);
}

bool OwnHost::any_child(const Behavior& graph) {
    if (graph.record->shape.masks > 1)
        return !graph.index->active.empty() || !graph.index->waiting.empty();
    return graph.record->shape.masks && (graph.masks->active || graph.masks->waiting);
}

void OwnHost::index(const lean::Instance<OwnHost>& in, lean::LinkedBody<OwnHost>& linked) {
    linked.index = std::make_unique<lean::GenericIndex>();
    auto& table = *linked.index;
    const lean::Procedure& p = *linked.procedure;
    const auto& at = in.records;
    table.targets.reserve(p.subs.size());
    for (const auto& sub : p.subs)
        table.targets[at.behaviors[sub.behavior]].sub = &sub;

    // Size is checked before shape in the body compiler. Only skip the ordinary scan when the
    // child masks have the graph's order and a target can never be a source.
    if (!linked.body || linked.body->refusal != lean::Refusal::Size)
        return;
    const lean::Source& s = in.compiled->source;
    const auto& g = s.behaviors[p.graph];
    const Node& graph = *at.behaviors[p.graph];
    if (g.children != g.subs || g.children.size() != graph.children.size() || g.children.empty() ||
        graph.record->shape.masks != (g.children.size() - 1) / ChildMasks::Children + 1)
        return;
    for (std::size_t n = 0; n < g.children.size(); ++n) {
        const Node& child = *at.behaviors[g.children[n]];
        if (child.graph != &graph || graph.children[n] != child.id)
            return;
    }
    for (std::uint32_t i = 0; i < g.links.size(); ++i) {
        const auto& link = s.links[g.links[i]];
        if (link.delay < 0)
            return;
        if (link.end != lean::None) {
            const auto& end = s.ios[link.end];
            if (end.owner == lean::None || end.input == (end.owner == p.graph))
                return;
        }
        if (link.start == lean::None)
            continue;
        const auto& from = s.ios[link.start];
        if (from.owner == lean::None || from.input != (from.owner == p.graph))
            return;
        if (from.input) {
            table.inputs[link.start].push_back(i);
        } else {
            const auto& outputs = s.behaviors[from.owner].outputs;
            const auto child = table.targets.find(at.behaviors[from.owner]);
            if (child == table.targets.end() || std::ranges::find(outputs, link.start) == outputs.end())
                return;
            child->second.links.push_back(i);
            if (active(*at.ios[link.start]))
                table.note(child->second);
        }
    }
    table.can_scan = true;
}

void OwnHost::scan(const lean::Instance<OwnHost>& in, lean::LinkedBody<OwnHost>& linked, Behavior& graph,
                   lean::Generic* work) const {
    namespace bf = program::behavior_flags;
    auto& table = *linked.index;
    const auto& at = in.records;
    const auto& s = in.compiled->source;
    const auto& g = s.behaviors[linked.procedure->graph];
    const auto on = [&](std::uint32_t io) {
        if (work)
            ++work->sources;
        return active(*at.ios[io]);
    };
    auto& fired = table.fired;
    fired.clear();
    for (const auto& [input, links] : table.inputs)
        if (on(input))
            fired.insert(fired.end(), links.begin(), links.end());
    const auto inspect = [&](lean::GenericIndex::Target& child) {
        child.pending = false;
        for (const auto i : child.links)
            if (on(s.links[g.links[i]].start))
                fired.push_back(i);
    };
    if (std::exchange(table.all_outputs, false)) {
        for (auto& item : table.targets)
            inspect(item.second);
    } else {
        for (auto* child : table.changed)
            inspect(*child);
    }
    table.changed.clear();

    // Follow the graph's link list here. The code after each call still follows the output's own list.
    std::ranges::sort(fired);
    for (const auto i : fired) {
        const auto l = g.links[i];
        if (s.links[l].delay != 0)
            queue_link(graph, *at.links[l]);
    }
    for (const auto i : fired)
        set_active(*at.ios[s.links[g.links[i]].start], false);
    for (const auto i : fired) {
        const auto& link = s.links[g.links[i]];
        if (link.delay != 0 || link.end == lean::None)
            continue;
        set_active(*at.ios[link.end], true);
        const auto& port = s.ios[link.end];
        if (port.input)
            add_flags(*at.behaviors[port.owner], bf::Active);
    }

    scanned(graph);
    clear_stack(graph);
    if (work)
        work->words += graph.record->shape.masks;
    for (std::size_t i = graph.record->shape.masks; i-- > 0;) {
        std::uint64_t bits = graph.masks[i].active;
        while (bits) {
            const auto bit = static_cast<unsigned>(std::bit_width(bits) - 1);
            bits &= ~lean::child_bit(bit);
            Node& b = *at.behaviors[g.children[i * ChildMasks::Children + bit]];
            add_flags(b, bf::Reserved0);
            push(graph, b);
        }
    }
}

// The delayed list of CheckBehaviorActivity (2.5, 2.6). No IN / OUT test, as there.
void OwnHost::walk_delayed(Behavior& graph) const {
    for (std::uint32_t i = 0; i < graph.record->shape.links; ++i) {
        Countdown& down = *graph.countdown(i);
        if (!down.waiting)
            continue;
        down.left = static_cast<std::int16_t>(down.left - 1);
        if (down.left > 0)
            continue;
        down = {0, 0};
        const Arc* const link = nodes_.find(graph.links[i]);
        Port* const to = link ? end(*link) : nullptr;
        if (!to)
            continue;
        if (Node* const next = owner(*to))
            add_flags(*next, program::behavior_flags::Active);
        set_active(*to, true);
    }
}

bool OwnHost::any_delayed(const Behavior& graph) {
    if (graph.index && graph.index->tracks_delays)
        return !graph.index->delayed.empty();
    std::uint32_t any = 0;
    const Countdown* const first = graph.record->countdowns();
    for (std::uint32_t i = 0; i < graph.record->shape.links; ++i)
        any |= std::bit_cast<std::uint32_t>(first[i]);  // whole words: the compiler takes several at a time
    return std::bit_cast<Countdown>(any).waiting != 0;
}

// FindNextBehaviorsToExecute (2.3): above the first entry, from the top, whose priority is not higher.
void OwnHost::insert(Behavior& graph, const Behavior& b, std::int32_t priority) const {
    auto at = graph.stack.end();
    const auto of = [this](Id id) {
        const program::Behavior* const p = m_.behavior(id);
        return p ? p->priority : 0;
    };
    while (at != graph.stack.begin() && priority < of(*(at - 1)))
        --at;
    graph.stack.insert(at, b.id);
}

std::vector<Node*> OwnHost::queued(const Behavior& graph) const {
    std::vector<Node*> list;
    for (const Id b : graph.stack)
        list.push_back(find(b));
    return list;
}

void OwnHost::pack(const lean::Instance<OwnHost>& script) {
    Node& root = *script.records.behaviors[0];
    const lean::Layout& layout = script.compiled->outline.layout;
    if (!lives(root) || this->root(root) != slot(root))
        return;
    std::vector<Nodes::Placed> placed;
    for (std::size_t b = 0; b < layout.records.size(); ++b)
        if (layout.records[b] != lean::None)
            placed.push_back({script.records.behaviors[b], layout.records[b]});
    const auto is_there = [&root](const Nodes::Placed& p) {
        return p.node->memory == root.memory &&
               p.node->memory.get() + p.at == reinterpret_cast<const std::byte*>(p.node->record);
    };
    if (!std::all_of(placed.begin(), placed.end(), is_there))
        own_.pack(placed, layout.bytes);
}

bool OwnHost::has_children(const lean::Instance<OwnHost>& script) {
    const std::vector<lean::Outline::Graph>& graphs = script.compiled->outline.graphs;
    for (std::size_t p = 0; p < graphs.size(); ++p) {
        if (script.code && (script.code->bodies.empty() || script.code->bodies[p].refusal != lean::Refusal::No))
            continue;
        const Node& graph = *script.records.behaviors[graphs[p].behavior];
        for (std::size_t n = 0; n < graphs[p].children.size(); ++n)
            if (const Node& child = *script.records.behaviors[graphs[p].children[n].behavior];
                child.graph != &graph || child_number(child) != n)
                return false;
    }
    return true;
}

}  // namespace reck2::own
