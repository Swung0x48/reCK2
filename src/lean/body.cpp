// The optimised code of a graph (docs/spec/lean-code.md section 8), made from
// the Source alone. The order of what a body does is the generic code's
// (compile.cpp); what is left out, and why it may be, is in the document.

#include "reck2/lean/body.hpp"

#include <algorithm>
#include <cstddef>
#include <optional>

#include "reck2/lean/block_table.hpp"

namespace reck2::lean {

namespace {

constexpr std::size_t MaxChildren = 64;  // bits of a word
constexpr std::size_t MaxArcs = 0xFFFF;

template <typename T>
std::optional<std::uint32_t> position(const std::vector<T>& list, const T& value) {
    const auto it = std::find(list.begin(), list.end(), value);
    return it == list.end() ? std::nullopt : std::optional<std::uint32_t>(static_cast<std::uint32_t>(it - list.begin()));
}

// The own inputs of a graph that start a link: the scan switches only those off.
std::vector<std::uint32_t> inputs_of(const Source& s, std::uint32_t graph) {
    std::vector<std::uint32_t> inputs;
    for (const std::uint32_t l : s.behaviors[graph].links) {
        const std::uint32_t io = s.links[l].start;
        if (io != None && s.ios[io].owner == graph && s.ios[io].input && !position(inputs, io))
            inputs.push_back(io);
    }
    return inputs;
}

// Whether `io` is an input of a graph `owner` that starts a link in it.
bool starts_link(const Source& s, std::uint32_t owner, std::uint32_t io) {
    return s.behaviors[owner].graph && position(inputs_of(s, owner), io);
}

// Whether a body calls a child by its kernel: the block table answers for the
// function it holds.
bool by_kernel(const Source::Behavior& b) {
    const Source::Function& f = b.function;
    const BlockRow* const row = b.graph || f.host != 0 ? nullptr : block_row(f.prototype, f.version);
    return row && holds_for(*row, f.name.empty() ? nullptr : f.name.c_str()) && called_by_kernel(*row, b.outputs.size());
}

class BodyCompiler {
public:
    BodyCompiler(const Source& s, const std::vector<std::uint32_t>& graphs, std::uint32_t graph)
        : s_(s), graphs_(graphs), graph_(graph), g_(s.behaviors[graph]) {}

    Body run() {
        for (const std::uint32_t c : g_.children)
            if (s_.behaviors[c].graph)
                out_.graphs.push_back(*position(graphs_, c));
        out_.inputs = inputs_of(s_, graph_);
        out_.refusal = refusal();
        if (out_.refusal == Refusal::No)
            emit_all();
        return std::move(out_);
    }

private:
    Refusal refusal() const;
    bool elsewhere(std::uint32_t io) const {
        return io != None && s_.ios[io].owner != graph_ && !position(g_.children, s_.ios[io].owner);
    }
    void emit_all();
    BodyInstr& emit(BodyOp op, std::uint32_t bit = 0, std::uint32_t a = 0) {
        return out_.code.emplace_back(BodyInstr{op, static_cast<std::uint8_t>(bit), a, 0, 0});
    }
    std::uint32_t here() const { return static_cast<std::uint32_t>(out_.code.size()); }
    void fire(std::uint32_t link, BodyOp undelayed);
    std::uint32_t delay_of(std::uint32_t link);

    const Source& s_;
    const std::vector<std::uint32_t>& graphs_;
    const std::uint32_t graph_;
    const Source::Behavior& g_;
    Body out_;
};

Refusal BodyCompiler::refusal() const {
    std::vector<std::uint32_t> links = g_.links;
    bool listed = true;
    for (const std::uint32_t c : g_.children) {
        for (const std::uint32_t o : s_.behaviors[c].outputs) {
            if (s_.ios[o].owner != c)
                return Refusal::Outside;
            for (const std::uint32_t l : s_.ios[o].links) {
                listed = listed && position(g_.links, l);
                links.push_back(l);
            }
        }
    }
    for (const std::uint32_t l : links)
        if (elsewhere(s_.links[l].start) || elsewhere(s_.links[l].end))
            return Refusal::Outside;
    for (const std::uint32_t c : g_.children) {
        std::size_t parents = c == 0 ? 1 : 0;  // the Source's own graph is nobody's child
        for (const std::uint32_t g : graphs_)
            parents += std::size_t{position(s_.behaviors[g].children, c).has_value()};
        if (parents != 1)
            return Refusal::Outside;
    }
    std::size_t arcs = out_.inputs.size();
    for (const std::uint32_t c : g_.children)
        arcs += s_.behaviors[c].outputs.size();
    if (g_.children.size() > MaxChildren || arcs > MaxArcs)
        return Refusal::Size;
    const auto own = [&](std::uint32_t io) { return s_.ios[io].owner == graph_; };
    const auto usual = [&](std::uint32_t l) {
        const Source::Link& link = s_.links[l];
        return (link.start == None || s_.ios[link.start].input == own(link.start)) &&
               (link.end == None || s_.ios[link.end].input != own(link.end)) && link.delay >= 0;
    };
    return listed && g_.children == g_.subs && std::all_of(links.begin(), links.end(), usual) ? Refusal::No
                                                                                              : Refusal::Shape;
}

std::uint32_t BodyCompiler::delay_of(std::uint32_t link) {
    for (std::uint32_t i = 0; i < out_.delays.size(); ++i)
        if (out_.delays[i].link == link)
            return i;
    Body::Delay d;
    d.link = link;
    d.io = s_.links[link].end;
    if (d.io != None && s_.ios[d.io].owner != graph_) {
        const std::uint32_t owner = s_.ios[d.io].owner;
        d.child = *position(g_.children, owner);
        d.input = starts_link(s_, owner, d.io);
    }
    out_.delays.push_back(d);
    return static_cast<std::uint32_t>(out_.delays.size() - 1);
}

void BodyCompiler::fire(std::uint32_t l, BodyOp undelayed) {
    const Source::Link& link = s_.links[l];
    if (link.delay != 0) {
        emit(link.delay == 1 ? BodyOp::Late : BodyOp::Long, 0, delay_of(l));
        return;
    }
    if (link.end == None)
        return;
    const std::uint32_t owner = s_.ios[link.end].owner;
    if (owner == graph_) {
        emit(BodyOp::SelfOut, 0, link.end);
        return;
    }
    const std::uint32_t child = *position(g_.children, owner);
    emit(undelayed, child, link.end);
    if (starts_link(s_, owner, link.end))
        emit(BodyOp::Input, child);
}

void BodyCompiler::emit_all() {
    // The scan: the delayed links in the graph's order, then each source off
    // and its targets on. No target is a source, so the inputs go one by one.
    out_.scan = here();
    for (const std::uint32_t l : g_.links) {
        const std::uint32_t start = s_.links[l].start;
        if (s_.links[l].delay == 0 || !position(out_.inputs, start))
            continue;
        const std::uint32_t test = here();
        emit(BodyOp::Test, 0, start);
        fire(l, BodyOp::Wake);
        out_.code[test].skip = here();
    }
    for (const std::uint32_t input : out_.inputs) {
        const std::uint32_t out = here();
        emit(BodyOp::Out, 0, input).arc = static_cast<std::uint32_t>(out_.arcs.size());
        Body::Arc arc;
        for (const std::uint32_t l : g_.links) {
            if (s_.links[l].start != input)
                continue;
            arc.push_back(l);
            if (s_.links[l].delay == 0)
                fire(l, BodyOp::Wake);
        }
        out_.code[out].skip = here();
        out_.arcs.push_back(std::move(arc));
    }
    out_.begin = here();
    emit(BodyOp::Begin);

    for (const std::uint32_t c : g_.children) {
        const Source::Behavior& child = s_.behaviors[c];
        const bool kernel = s_.options.kernels && by_kernel(child);
        out_.children.push_back({c, child.graph ? *position(graphs_, c) : None, child.priority, here(), kernel});
        out_.flat = out_.flat && child.priority == out_.children[0].priority;
        for (std::uint32_t n = 0; n < child.outputs.size(); ++n) {
            const std::uint32_t o = child.outputs[n];
            const std::uint32_t out = here();
            emit(kernel ? BodyOp::Opened : BodyOp::Out, kernel ? n : 0, o).arc = static_cast<std::uint32_t>(out_.arcs.size());
            for (const std::uint32_t l : s_.ios[o].links)
                fire(l, BodyOp::Want);
            out_.code[out].skip = here();
            out_.arcs.push_back(s_.ios[o].links);
        }
        emit(BodyOp::Next);
    }
}

}  // namespace

std::string_view text(Refusal refusal) {
    switch (refusal) {
    case Refusal::No: return "has a body";
    case Refusal::Outside: return "a link or a child of another graph";
    case Refusal::Size: return "more than 64 children, or 65535 inputs and outputs";
    case Refusal::Shape: return "children or links of an unusual shape";
    }
    return "";
}

std::vector<Body> make_bodies(const Source& source, const std::vector<std::uint32_t>& graphs) {
    std::vector<Body> bodies;
    for (const std::uint32_t g : graphs)
        bodies.push_back(BodyCompiler(source, graphs, g).run());
    if (std::any_of(bodies.begin(), bodies.end(), [](const Body& b) { return b.refusal == Refusal::Outside; }))
        for (Body& b : bodies)
            b.refusal = Refusal::Outside;
    return bodies;
}

}  // namespace reck2::lean
