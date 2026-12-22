#include "reck2/lean/source.hpp"

#include <algorithm>
#include <cstddef>
#include <unordered_map>

namespace reck2::lean {

using state::BehaviorRecord;
using state::IoRecord;
using state::LinkRecord;
using state::Runs;

namespace {

class Reader {
public:
    Reader(const program::Module& m, Options options) : m_(m) { out_.source.options = options; }

    Reading run(BehaviorRecord& graph, std::span<BehaviorRecord* const> queued) {
        graph_of(&graph);
        for (std::size_t i = 0; i < graphs_.size(); ++i)
            read_graph(graphs_[i], i == 0 ? queued : std::span<BehaviorRecord* const>{});
        return std::move(out_);
    }

private:
    // The number of a record, given at its first use with what is read of it
    // wherever it stands.
    template <typename R, typename S>
    std::uint32_t number(R* record, std::vector<R*>& records, std::vector<S>& sources) {
        const auto [it, added] = numbers_.try_emplace(record, static_cast<std::uint32_t>(records.size()));
        if (added) {
            records.push_back(record);
            sources.emplace_back();
        }
        return it->second;
    }

    std::uint32_t behavior(BehaviorRecord* b) {
        const std::uint32_t n = number(b, out_.records.behaviors, out_.source.behaviors);
        Source::Behavior& s = out_.source.behaviors[n];
        s.graph = b->runs == Runs::Graph;
        s.priority = b->priority;
        s.function = function(b->function);
        return n;
    }
    Source::Function function(program::Kernel k) const {
        if (k.host != 0)
            return {{}, 0, k.host};
        const program::Prototype* p = m_.prototype(k.prototype);
        return p ? Source::Function{p->guid, p->version, 0} : Source::Function{};
    }
    std::uint32_t io(IoRecord* io) {
        const std::uint32_t n = number(io, out_.records.ios, out_.source.ios);
        const std::uint32_t owner = io->owner ? behavior(io->owner) : None;
        out_.source.ios[n].owner = owner;
        out_.source.ios[n].input = io->input;
        return n;
    }
    std::uint32_t link(LinkRecord* l) {
        const std::uint32_t n = number(l, out_.records.links, out_.source.links);
        const std::uint32_t start = l->start ? io(l->start) : None;
        const std::uint32_t end = l->end ? io(l->end) : None;
        out_.source.links[n] = {start, end, l->initial_delay};
        return n;
    }

    void graph_of(BehaviorRecord* g) {
        if (std::find(graphs_.begin(), graphs_.end(), g) == graphs_.end())
            graphs_.push_back(g);
    }

    void read_graph(BehaviorRecord* g, std::span<BehaviorRecord* const> queued) {
        const std::uint32_t n = behavior(g);
        std::vector<std::uint32_t> links;
        std::vector<std::uint32_t> children;
        for (LinkRecord* l : g->links)
            links.push_back(link(l));
        std::vector<BehaviorRecord*> subs;
        const auto sub = [&subs, g](BehaviorRecord* b) {
            if (b != g && std::find(subs.begin(), subs.end(), b) == subs.end())
                subs.push_back(b);
        };
        for (BehaviorRecord* c : g->children) {
            children.push_back(behavior(c));
            sub(c);
        }
        // read_sub adds what a sub's links queue, so the lists grow.
        std::size_t done = 0;
        for (; done < subs.size(); ++done)
            read_sub(subs[done], sub);
        for (BehaviorRecord* q : queued)  // the graph itself too, if someone put it there
            if (std::find(subs.begin(), subs.end(), q) == subs.end())
                subs.push_back(q);
        for (; done < subs.size(); ++done)
            read_sub(subs[done], sub);

        std::vector<std::uint32_t> numbers;
        for (BehaviorRecord* s : subs)
            numbers.push_back(behavior(s));
        Source::Behavior& s = out_.source.behaviors[n];
        s.links = std::move(links);
        s.children = std::move(children);
        s.subs = std::move(numbers);
    }

    // A behaviour a graph can run: its outputs with their own link lists. An
    // undelayed link onto an input queues the input's owner.
    template <typename Sub>
    void read_sub(BehaviorRecord* b, const Sub& sub) {
        const std::uint32_t n = behavior(b);
        std::vector<std::uint32_t> outputs;
        for (IoRecord* out : b->outputs) {
            const std::uint32_t o = io(out);
            outputs.push_back(o);
            std::vector<std::uint32_t> links;
            for (LinkRecord* l : out->links) {
                links.push_back(link(l));
                if (l->initial_delay == 0 && l->end && l->end->input && l->end->owner)
                    sub(l->end->owner);
            }
            out_.source.ios[o].links = std::move(links);
        }
        out_.source.behaviors[n].outputs = std::move(outputs);
        if (b->runs == Runs::Graph)
            graph_of(b);
    }

    const program::Module& m_;
    Reading out_;
    std::unordered_map<const void*, std::uint32_t> numbers_;  // by record; only looked up
    std::vector<BehaviorRecord*> graphs_;                     // to read, in order of discovery
};

}  // namespace

Reading read(const program::Module& m, BehaviorRecord& graph, std::span<BehaviorRecord* const> queued, Options options) {
    return Reader(m, options).run(graph, queued);
}

}  // namespace reck2::lean
