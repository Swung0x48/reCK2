#pragma once

// The front end (docs/spec/lean-code.md section 3): reads a graph of a host
// into a Source, and gives what stands behind each number, the address table
// of an instance.
//
// The Host says what a program is made of. The parts of the library that touch
// one, this file, executor.hpp and driver.hpp, are templates over it; there are
// two, the one that owns the scripts' state (own/own_host.hpp) and the one over
// CK's own objects (hosts/lean/ck_host.hpp). The front end asks it, for its types Behavior, Io
// and Link:
//
//   is_graph(b)  priority(b)  function(b): what Source::Behavior holds
//   children(b)  links(b)  outputs(b)  links(io): lists of pointers, in order,
//       without what is gone
//   owner(io)  is_input(io)  start(link)  end(link)  delay(link)
//
// and one that owns the scripts' state (Options::owned):
//
//   shape(b): of its record
//   place(io, owner)  place(link, graph): number of its word there; None: it
//       lies elsewhere

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <stdexcept>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

#include "reck2/lean/source.hpp"

namespace reck2::lean {

// What stands behind a Source's numbers.
template <typename Behavior, typename Io, typename Link>
struct RecordTable {
    std::vector<Behavior*> behaviors;
    std::vector<Io*> ios;
    std::vector<Link*> links;

    bool operator==(const RecordTable&) const = default;
};

template <typename Host>
using Records = RecordTable<typename Host::Behavior, typename Host::Io, typename Host::Link>;

template <typename Host>
struct Reading {
    Source source;
    Records<Host> records;
};

// Whether the host owns the scripts' state (Options::owned).
template <typename Host>
concept OwnsState = requires(Host& host, typename Host::Behavior& b) { host.shape(b); };

template <typename Host>
class Reader {
public:
    using Behavior = typename Host::Behavior;
    using Io = typename Host::Io;
    using Link = typename Host::Link;

    // Reads `graph`, which runs as a graph. `queued`: behaviors its code must
    // be able to go on from besides those its lists lead to, for an Execute
    // that is continued in the middle (what is on its stack, the child that
    // just returned).
    static Reading<Host> read(Host& host, Behavior& graph, std::span<Behavior* const> queued, Options options) {
        Reader r(host, options);
        r.add_graph(&graph);
        for (std::size_t i = 0; i < r.graphs_.size(); ++i)
            r.read_graph(r.graphs_[i], i == 0 ? queued : std::span<Behavior* const>{});
        return std::move(r.out_);
    }

private:
    Reader(Host& host, Options options) : host_(host) { out_.source.options = options; }

    // The number of a record, given at its first use; only then is it `added`,
    // and what stands of it wherever it is used is read.
    struct Number {
        std::uint32_t n;
        bool added;
    };
    template <typename R, typename S>
    Number number(R* record, std::vector<R*>& records, std::vector<S>& sources) {
        const auto [it, added] = numbers_.try_emplace(record, static_cast<std::uint32_t>(records.size()));
        if (added) {
            if (records.size() >= None - 1)
                throw std::length_error("too many script records");
            records.push_back(record);
            sources.emplace_back();
        }
        return {it->second, added};
    }

    std::uint32_t behavior(Behavior* b) {
        const auto [n, added] = number(b, out_.records.behaviors, out_.source.behaviors);
        if (!added)
            return n;
        Source::Behavior& s = out_.source.behaviors[n];
        s.graph = host_.is_graph(*b);
        s.priority = host_.priority(*b);
        s.function = host_.function(*b);
        if constexpr (OwnsState<Host>)
            s.shape = host_.shape(*b);
        return n;
    }
    std::uint32_t io(Io* io) {
        const auto [n, added] = number(io, out_.records.ios, out_.source.ios);
        if (!added)
            return n;
        Behavior* const by = host_.owner(*io);
        const std::uint32_t owner = by ? behavior(by) : None;
        out_.source.ios[n].owner = owner;
        out_.source.ios[n].input = host_.is_input(*io);
        if constexpr (OwnsState<Host>)
            out_.source.ios[n].place = by ? host_.place(*io, *by) : None;
        return n;
    }
    std::uint32_t link(Link* l) {
        const auto [n, added] = number(l, out_.records.links, out_.source.links);
        if (!added)
            return n;
        Io* const from = host_.start(*l);
        Io* const to = host_.end(*l);
        const std::uint32_t start = from ? io(from) : None;
        const std::uint32_t end = to ? io(to) : None;
        out_.source.links[n].start = start;
        out_.source.links[n].end = end;
        out_.source.links[n].delay = host_.delay(*l);
        return n;
    }

    // Even an empty hash table can allocate. A duplicate at exactly one word still fits.
    using Seen = std::optional<std::unordered_set<Behavior*>>;
    static void append(std::vector<Behavior*>& list, Seen& seen, Behavior* b) {
        if (list.size() <= own::ChildMasks::Children) {
            if (std::ranges::find(list, b) != list.end())
                return;
        } else {
            if (!seen)
                seen.emplace(list.begin(), list.end());
            if (!seen->insert(b).second)
                return;
        }
        list.push_back(b);
    }
    void add_graph(Behavior* g) { append(graphs_, known_, g); }

    void read_graph(Behavior* g, std::span<Behavior* const> queued) {
        const std::uint32_t n = behavior(g);
        std::vector<std::uint32_t> links;
        std::vector<std::uint32_t> children;
        const auto& arcs = host_.links(*g);
        links.reserve(arcs.size());
        for (Link* l : arcs) {
            links.push_back(link(l));
            if constexpr (OwnsState<Host>)
                if (const std::uint32_t place = host_.place(*l, *g); place != None) {
                    out_.source.links[links.back()].graph = n;
                    out_.source.links[links.back()].place = place;
                }
        }
        std::vector<Behavior*> subs;
        Seen listed;
        const auto sub = [&](Behavior* b) {
            if (b != g)
                append(subs, listed, b);
        };
        const auto& list = host_.children(*g);
        children.reserve(list.size());
        subs.reserve(list.size());
        for (Behavior* c : list) {
            children.push_back(behavior(c));
            sub(c);
        }
        // read_sub adds what a sub's links queue, so the lists grow.
        std::size_t done = 0;
        for (; done < subs.size(); ++done)
            read_sub(subs[done], sub);
        for (Behavior* q : queued)  // the graph itself too, if someone put it there
            append(subs, listed, q);
        for (; done < subs.size(); ++done)
            read_sub(subs[done], sub);

        std::vector<std::uint32_t> numbers;
        numbers.reserve(subs.size());
        for (Behavior* s : subs)
            numbers.push_back(behavior(s));
        Source::Behavior& s = out_.source.behaviors[n];
        s.links = std::move(links);
        s.children = std::move(children);
        s.subs = std::move(numbers);
    }

    // A behavior a graph can run: its outputs with their own link lists. An
    // undelayed link onto an input queues the input's owner.
    template <typename Sub>
    void read_sub(Behavior* b, const Sub& sub) {
        const std::uint32_t n = behavior(b);
        std::vector<std::uint32_t> outputs;
        const auto& ports = host_.outputs(*b);
        outputs.reserve(ports.size());
        for (Io* out : ports) {
            const std::uint32_t o = io(out);
            outputs.push_back(o);
            std::vector<std::uint32_t> links;
            const auto& arcs = host_.links(*out);
            links.reserve(arcs.size());
            for (Link* l : arcs) {
                links.push_back(link(l));
                Io* const to = host_.delay(*l) == 0 ? host_.end(*l) : nullptr;
                if (to && host_.is_input(*to) && host_.owner(*to))
                    sub(host_.owner(*to));
            }
            out_.source.ios[o].links = std::move(links);
        }
        out_.source.behaviors[n].outputs = std::move(outputs);
        if (host_.is_graph(*b))
            add_graph(b);
    }

    Host& host_;
    Reading<Host> out_;
    std::unordered_map<const void*, std::uint32_t> numbers_;  // by record; only looked up
    Seen known_;
    std::vector<Behavior*> graphs_;                           // to read, in order of discovery
};

}  // namespace reck2::lean
