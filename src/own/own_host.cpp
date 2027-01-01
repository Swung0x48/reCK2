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
        if (State* const s = nodes_.kept(id))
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
    return p ? nodes_.kept(p->owner) : nullptr;
}

bool OwnGraph::is_input(const Io& io) const {
    namespace of = program::object_flags;
    const program::Io* const p = m_.io(io.id);
    return p && (p->object_flags & of::IoTypeMask) == of::IoIn;
}

Port* OwnGraph::start(const Link& l) const {
    const program::Link* const p = m_.link(l.id);
    return p ? nodes_.kept(p->start) : nullptr;
}

Port* OwnGraph::end(const Link& l) const {
    const program::Link* const p = m_.link(l.id);
    return p ? nodes_.kept(p->end) : nullptr;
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
        l.set_left(delay(l));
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
        table.targets.try_emplace(at.behaviors[sub.behavior], lean::GenericIndex::Target{&sub, {}, false});

    if (!linked.wide)
        return;
    const auto& s = in.compiled->source;
    const auto& g = s.behaviors[p.graph];
    Node& graph = *at.behaviors[p.graph];
    if (g.children.size() != graph.children.size() || g.links.size() != graph.links.size())
        return;
    for (std::size_t n = 0; n < g.children.size(); ++n) {
        const auto c = g.children[n];
        const Node& child = *at.behaviors[c];
        if (child.graph != &graph || child_number(child) != n)
            return;
        const auto& outputs = s.behaviors[c].outputs;
        if (outputs.size() != child.record->shape.outputs)
            return;
        auto pos = linked.children[n].segment;
        auto after = p.subs[n].after;
        for (std::uint32_t i = 0; i < outputs.size(); ++i) {
            if (s.ios[outputs[i]].place != child.record->shape.inputs + i)
                return;
            if (outputs.size() > SparseSet::Width) {
                table.targets.at(&child).segments.push_back({pos, after});
                pos = linked.code[pos].skip;
                after = in.code->code[after + 1].a;  // IoGet, BranchFalse to the next test
            }
        }
        if (outputs.size() > SparseSet::Width)
            table.targets.at(&child).segments.push_back({pos, after});
    }
    for (std::uint32_t i = 0; i < g.links.size(); ++i) {
        const auto& link = s.links[g.links[i]];
        if (link.graph != p.graph || link.place != i)
            return;
        if (link.start == lean::None)
            continue;
        const auto& from = s.ios[link.start];
        if (from.place == lean::None)
            return;
        if (from.input)
            table.inputs[from.place].push_back(i);
        else
            table.outputs[link.start].push_back(i);
    }
    if (graph.links.size() > SparseSet::Width)
        graph.track_delays();
    table.can_scan = true;
}

// The runner announces external writes before they happen. Inspect the final ports on the
// next read. An unlinked output can stay open through any number of generic executions.
bool OwnHost::ready(const lean::Instance<OwnHost>& in, const lean::LinkedBody<OwnHost>& linked) {
    auto& table = *linked.index;
    const Node& graph = *in.records.behaviors[linked.procedure->graph];
    if (!graph.stack.empty())
        return false;
    table.inspect_all();
    const auto settled = [&](lean::GenericIndex::Target* target) {
        const Node& b = *in.records.behaviors[target->sub->behavior];
        const auto count = b.record->shape.outputs;
        const auto* words = b.output(0);
        const bool open = count > SparseSet::Width ? !b.index->outputs.empty()
            : std::any_of(words, words + count, [](std::uint32_t word) { return word != 0; });
        target->pending = open || (b.record->flags & program::behavior_flags::Reserved0);
        return !target->pending;
    };
    std::erase_if(table.changed, settled);
    if (!table.changed.empty())
        return false;
    bool known = true;
    const auto& links = in.compiled->source.behaviors[linked.procedure->graph].links;
    graph.each_delay([&](std::uint32_t i) { known &= linked.wide->delays.contains(in.records.links[links[i]]); });
    return known;
}

void OwnHost::scan(const lean::Instance<OwnHost>& in, lean::LinkedBody<OwnHost>& linked, Behavior& graph,
                   lean::Generic* work, bool body) const {
    namespace bf = program::behavior_flags;
    auto& table = *linked.index;
    const auto& at = in.records;
    const auto& s = in.compiled->source;
    const auto& g = s.behaviors[linked.procedure->graph];
    auto& fired = table.fired;
    fired.clear();
    const auto append = [&](const auto& map, std::uint32_t n) {
        if (const auto it = map.find(n); it != map.end())
            fired.insert(fired.end(), it->second.begin(), it->second.end());
    };
    if (body && !table.can_scan) {
        // A port outside its owner's record has no position in the sparse index.
        for (std::uint32_t i = 0; i < g.links.size(); ++i) {
            const auto io = s.links[g.links[i]].start;
            if (io != lean::None && s.ios[io].owner == linked.procedure->graph && active(*at.ios[io]))
                fired.push_back(i);
        }
    } else if (graph.record->shape.inputs > SparseSet::Width) {
        graph.index->inputs.each([&](std::uint32_t n) {
            if (work)
                ++work->sources;
            append(table.inputs, n);
        });
    } else {
        for (const auto& [input, links] : table.inputs) {
            if (work)
                ++work->sources;
            if (*graph.port(input))
                fired.insert(fired.end(), links.begin(), links.end());
        }
    }
    if (!body) {
        if (work && table.all_outputs)
            ++work->bulk;
        table.inspect_all();
        for (auto* target : table.changed) {
            const auto b = target->sub->behavior;
            const Node& child = *at.behaviors[b];
            const auto& outputs = s.behaviors[b].outputs;
            if (outputs.size() > SparseSet::Width) {
                child.index->outputs.each([&](std::uint32_t n) {
                    if (work)
                        ++work->sources;
                    append(table.outputs, outputs[n]);
                });
            } else {
                for (const auto io : outputs) {
                    if (work)
                        ++work->sources;
                    if (active(*at.ios[io]))
                        append(table.outputs, io);
                }
            }
        }
    }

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

    if (body)
        return;
    scanned(graph);
    // A limit hit can leave reservations behind even after the stack itself is cleared.
    for (const auto id : graph.stack)
        table.touched(find(id));
    clear_stack(graph);
    graph.active_words([&](std::uint32_t i) {
        if (work)
            ++work->words;
        std::uint64_t bits = graph.masks[i].active;
        while (bits) {
            const auto bit = static_cast<unsigned>(std::bit_width(bits) - 1);
            bits &= ~lean::child_bit(bit);
            Node& b = *at.behaviors[g.children[i * ChildMasks::Children + bit]];
            add_flags(b, bf::Reserved0);
            push(graph, b);
        }
    }, true);
}

// The delayed list of CheckBehaviorActivity (2.5, 2.6). No IN / OUT test, as there.
void OwnHost::walk_delayed(Behavior& graph, lean::Generic* work) const {
    graph.each_delay([&](std::uint32_t i) {
        if (work)
            ++work->delays;
        const Countdown& down = *graph.countdown(i);
        state::write(&down, {static_cast<std::int16_t>(down.left - 1), down.waiting});
        if (down.left > 0)
            return;
        state::write(&down, {0, 0});
        if (graph.index && graph.index->tracks_delays)
            graph.index->delayed.set(i, false);
        const Arc* const link = nodes_.find(graph.links[i]);
        Port* const to = link ? end(*link) : nullptr;
        if (!to)
            return;
        if (Node* const next = owner(*to))
            add_flags(*next, program::behavior_flags::Active);
        set_active(*to, true);
    });
}

bool OwnHost::any_delayed(const Behavior& graph) {
    if (graph.index && graph.index->tracks_delays)
        return !graph.index->delayed.empty();
    std::uint32_t any = 0;
    const Countdown* const first = graph.countdown(0);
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
