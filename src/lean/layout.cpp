#include "reck2/lean/layout.hpp"

#include <algorithm>
#include <cstddef>
#include <unordered_set>

#include "reck2/own/record.hpp"
#include "reck2/state/memory.hpp"

namespace reck2::lean {

namespace {

// The behaviors below and with the Source's graph, neighbors in the order they run: a graph, then what its inputs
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
        std::unordered_set<std::uint32_t> members;
        if (b.children.size() > own::ChildMasks::Children)
            members.insert(b.children.begin(), b.children.end());
        const auto starts_here = [&](std::uint32_t l) {
            const std::uint32_t start = s_.links[l].start;
            return start != None && s_.ios[start].owner == g;
        };
        for (const std::uint32_t l : b.links)
            if (starts_here(l))
                follow(b, members, l);
        for (const std::uint32_t c : b.children)
            chain(b, members, c);
    }
    // `first` and all that runs after it, depth first. A list and no recursion: a chain can be as long as a graph.
    void chain(const Source::Behavior& parent, const std::unordered_set<std::uint32_t>& members, std::uint32_t first) {
        if (seen_[first])
            return;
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
                    if (const std::uint32_t t = target(parent, members, *l); t != None)
                        next.push_back(t);
        }
    }
    void follow(const Source::Behavior& parent, const std::unordered_set<std::uint32_t>& members, std::uint32_t link) {
        if (const std::uint32_t t = target(parent, members, link); t != None)
            chain(parent, members, t);
    }
    // The child of `parent` that the link starts in the same Execute.
    std::uint32_t target(const Source::Behavior& parent, const std::unordered_set<std::uint32_t>& members, std::uint32_t link) const {
        const Source::Link& l = s_.links[link];
        if (l.delay != 0 || l.end == None)
            return None;
        const std::uint32_t owner = s_.ios[l.end].owner;
        const bool child = !members.empty() ? members.contains(owner)
                                            : std::ranges::find(parent.children, owner) != parent.children.end();
        return child ? owner : None;
    }

    const Source& s_;
    std::vector<bool> seen_;
};

}  // namespace

std::uint32_t Layout::port(const Source& source, std::uint32_t io) const {
    const Source::Io& p = source.ios[io];
    if (!bytes || p.owner == None || p.place == None || records[p.owner] == None)
        return None;
    return records[p.owner] + static_cast<std::uint32_t>(own::NodeRecord::port_at(p.place));
}

std::uint32_t Layout::countdown(const Source& source, std::uint32_t link) const {
    const Source::Link& l = source.links[link];
    if (!bytes || l.graph == None || l.place == None || records[l.graph] == None)
        return None;
    const Source::Behavior& g = source.behaviors[l.graph];
    return records[l.graph] + static_cast<std::uint32_t>(own::NodeRecord::countdown_at(g.shape, l.place));
}

Layout make_layout(const Source& source, std::span<const std::uint32_t> graphs) {
    Layout layout;
    layout.records.assign(source.behaviors.size(), None);
    // Every word of it has to find its marks. A script that does not fit runs on loose records.
    constexpr std::uint64_t limit = state::Heap::Most;
    std::uint32_t at = 0;
    for (const std::uint32_t b : Order(source).list) {
        const Source::Behavior& s = source.behaviors[b];
        layout.records[b] = at;
        const auto bytes = own::NodeRecord::wide_bytes(s.shape);
        if (bytes > limit - at)
            return {};
        at += static_cast<std::uint32_t>(bytes);  // every record ends at a mask boundary
    }
    layout.scratch = Layout::HeaderBytes;
    if (graphs.size() > (INT32_MAX - layout.scratch) / Layout::QueueBytes)  // stencil displacements are signed
        return {};
    for (const std::uint32_t g : graphs) {
        const std::uint32_t record = layout.records[g];
        layout.graphs.push_back(
            record == None ? None
                           : record + static_cast<std::uint32_t>(own::NodeRecord::masks_at(source.behaviors[g].shape)));
        layout.queues.push_back(layout.scratch);
        layout.scratch += Layout::QueueBytes;
    }
    layout.bytes = at;
    return layout;
}

}  // namespace reck2::lean
