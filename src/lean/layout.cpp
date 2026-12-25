#include "reck2/lean/layout.hpp"

#include <algorithm>
#include <cstddef>

#include "reck2/own/record.hpp"

namespace reck2::lean {

namespace {

constexpr std::uint32_t aligned(std::uint32_t at) {
    constexpr std::uint32_t Mask = alignof(std::uint64_t) - 1;
    return (at + Mask) & ~Mask;
}

// The behaviours below and with the Source's graph, neighbours in the order they run: a graph, then what its inputs
// start, each child followed by what its outputs start; then the children no such way leads to.
class Order {
public:
    explicit Order(const Source& s) : s_(s), seen_(s.behaviors.size()) { graph(0); }

    std::vector<std::uint32_t> list;

private:
    void graph(std::uint32_t g) {
        list.push_back(g);
        seen_[g] = true;
        const Source::Behavior& b = s_.behaviors[g];
        const auto starts_here = [&](std::uint32_t l) {
            const std::uint32_t start = s_.links[l].start;
            return start != None && s_.ios[start].owner == g;
        };
        for (const std::uint32_t l : b.links)
            if (starts_here(l))
                follow(b, l);
        for (const std::uint32_t c : b.children)
            chain(b, c);
    }
    // `first` and all that runs after it, depth first. A list and no recursion: a chain can be as long as a graph.
    void chain(const Source::Behavior& parent, std::uint32_t first) {
        std::vector<std::uint32_t> next{first};
        while (!next.empty()) {
            const std::uint32_t b = next.back();
            next.pop_back();
            if (seen_[b])
                continue;
            if (s_.behaviors[b].graph) {
                graph(b);
            } else {
                list.push_back(b);
                seen_[b] = true;
            }
            const std::vector<std::uint32_t>& outputs = s_.behaviors[b].outputs;
            for (auto o = outputs.rbegin(); o != outputs.rend(); ++o)
                for (auto l = s_.ios[*o].links.rbegin(); l != s_.ios[*o].links.rend(); ++l)
                    if (const std::uint32_t t = target(parent, *l); t != None)
                        next.push_back(t);
        }
    }
    void follow(const Source::Behavior& parent, std::uint32_t link) {
        if (const std::uint32_t t = target(parent, link); t != None)
            chain(parent, t);
    }
    // The child of `parent` that the link starts in the same Execute.
    std::uint32_t target(const Source::Behavior& parent, std::uint32_t link) const {
        const Source::Link& l = s_.links[link];
        if (l.delay != 0 || l.end == None)
            return None;
        const std::uint32_t owner = s_.ios[l.end].owner;
        const bool child = std::find(parent.children.begin(), parent.children.end(), owner) != parent.children.end();
        return child ? owner : None;
    }

    const Source& s_;
    std::vector<bool> seen_;
};

}  // namespace

std::uint32_t Layout::port(const Source& source, std::uint32_t io) const {
    const Source::Io& p = source.ios[io];
    if (p.owner == None || p.place == None || records[p.owner] == None)
        return None;
    return records[p.owner] + static_cast<std::uint32_t>(own::NodeRecord::port_at(p.place));
}

std::uint32_t Layout::countdown(const Source& source, std::uint32_t link) const {
    const Source::Link& l = source.links[link];
    if (l.graph == None || records[l.graph] == None)
        return None;
    const Source::Behavior& g = source.behaviors[l.graph];
    return records[l.graph] + static_cast<std::uint32_t>(own::NodeRecord::countdown_at(g.shape, l.place));
}

Layout make_layout(const Source& source, std::span<const std::uint32_t> graphs) {
    Layout layout;
    layout.records.assign(source.behaviors.size(), None);
    std::uint32_t at = Layout::HeaderBytes;
    for (const std::uint32_t b : Order(source).list) {
        const Source::Behavior& s = source.behaviors[b];
        layout.records[b] = at;
        at = aligned(at + static_cast<std::uint32_t>(own::NodeRecord::bytes(s.shape)));
    }
    for (const std::uint32_t g : graphs) {
        const std::uint32_t record = layout.records[g];
        layout.graphs.push_back(
            record == None ? None
                           : record + static_cast<std::uint32_t>(own::NodeRecord::masks_at(source.behaviors[g].shape)));
        layout.queues.push_back(at);
        at += Layout::QueueBytes;
    }
    layout.bytes = at;
    return layout;
}

}  // namespace reck2::lean
