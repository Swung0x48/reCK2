#pragma once

// Only indexed libraries use Frame::work. The engine owns the queues, port indexes and countdowns.
// A region runs until the next child lies elsewhere. Outputs point into ordered spans, so a large fan-out
// does not make the function any larger.

#include <bit>
#include <cstdint>
#include <span>

#include "reck2/lean/native_steps.hpp"

namespace reck2::lean::native::regions {

using Index = std::uint32_t;
inline constexpr Index RegionSize = 128;
inline constexpr Index Width = 64;
static_assert(RegionSize % Width == 0);
inline constexpr Index Tail = UINT32_MAX;
inline constexpr Index Limit = Tail - 1;

struct Target {
    enum Kind : Index { Want, Self, Delay } kind;
    Index number;  // child, output IO or link
    Index input;   // IO of Want
    Index port = Tail;  // direct input write, when there is no port index to update
};

struct Output {
    Index first, end;  // targets
    Index port;
};

struct Child {
    Index behavior, first;  // behavior number and first output
    Index binding;          // base of the site's refs or procedure of a child graph
    Index count;            // outputs, or Tail for indexed port access
};

class Work {
public:
    virtual void begin(Index graph) = 0;
    virtual Index pop(Index graph, std::int32_t limit) = 0;
    // A flat queue with nothing pushed has no pending child below its first set bit.
    Index freeBelow = 0;
    std::int64_t* calls = nullptr;
    virtual void summarize(Index graph, Index word, bool active) = 0;
    virtual bool tail(Index graph) = 0;
    virtual void fire(Index graph, std::span<const Target> targets) = 0;
    // Take the next open port from this output onward. Tail when none is left.
    virtual Index take(Index graph, Index child, Index from) = 0;

protected:
    ~Work() = default;
};

struct Step;
using Region = void (*)(Step&);

struct Procedure {
    Index parent, child;  // where this graph returns
    Index first;          // region of child zero
    Index masks;
};

struct Step {
    const Frame& frame;
    Work& work;
    Header& header;
    const Output* outputs;
    const Target* targets;
    Frame view;
    Graph* masks = nullptr;
    Index graph = 0, child = 0, down = Tail;
    bool returning = false, again = false;
    std::uint64_t opened = 0;
    Index next = Tail;
    bool cached = false;

    bool advance(Index region) {
        if (next != Tail) {
            child = next;
            next = Tail;
            cached = true;
            return true;  // direct edges stay in the current word
        }
        cached = false;
        if (header.changed || down != Tail) [[unlikely]]
            return false;
        child = work.pop(graph, frame.limit);
        return child / RegionSize == region;
    }

    void fire(Index output) const {
        const Output& o = outputs[output];
        if (o.end != o.first)
            work.fire(graph, {targets + o.first, o.end - o.first});
    }

    void ports(const Child& c) const {
        if (!header.changed)
            for (Index i = work.take(graph, child, 0); i != Tail; i = work.take(graph, child, i + 1))
                fire(c.first + i);
    }

    void call(const Child& c, std::uint64_t& active) {
        opened = 0;
        header.at = c.behavior;
        again = frame.host->call(c.behavior);
        if (header.changed) [[unlikely]]
            return;
        if (c.count > Width) {
            ports(c);
            return;
        }
        for (Index i = 0; i < c.count; ++i)
            if (take(at<std::uint32_t>(frame.s, outputs[c.first + i].port)))
                opened |= std::uint64_t{1} << i;
        finish(c, active, false);
    }

    void kernel(const Child& c, std::uint64_t& active) {
        header.at = c.behavior;
        opened = frame.host->kernel(c.behavior, again);
        if (!header.changed)
            finish(c, active, false);
    }

    template <auto function>
    void site(const Child& c, std::uint64_t& active) {
        header.at = c.behavior;
        header.opened = 0;
        RECK2_VISITED(frame, c.behavior);
        view.ref = c.binding ? frame.ref + c.binding : frame.ref;
        again = function(view, c.behavior, opened);
        if (header.changed) [[unlikely]] {
            opened = header.opened;
            return;
        }
        finish(c, active, true);
    }

    void finish(const Child& c, std::uint64_t& active, bool ran_site) {
        const Index word = child / Width;
        // A single output with a single flat, unqueued successor: fuse the wake and pop.
        // Publish the combined mask before another kernel can fault or call out.
        if (std::has_single_bit(opened)) {
            const Output& o = outputs[c.first + static_cast<Index>(std::countr_zero(opened))];
            if (o.end == o.first + 1) {
                const Target& to = targets[o.first];
                if (to.port != Tail && to.number / Width == word && to.number < work.freeBelow && *work.calls <= frame.limit) {
                    ++*work.calls;
                    at<std::uint32_t>(frame.s, to.port) = PortOn;
                    next = to.number;
                }
            }
        }
        if (ran_site || next != Tail) {
            const auto before = ran_site && cached ? active : masks[word].active;
            active = before;
            if (ran_site) {
                const auto bit = std::uint64_t{1} << (child % Width);
                active = again ? active | bit : active & ~bit;
            }
            if (next != Tail)
                active |= std::uint64_t{1} << (next % Width);
            masks[word].active = active;
            if ((before == 0) != (active == 0))
                work.summarize(graph, word, active != 0);
        }
        if (next != Tail)
            return;
        for (auto bits = opened; bits; bits &= bits - 1)
            fire(c.first + static_cast<Index>(std::countr_zero(bits)));
    }

    void subgraph(const Child& c, Index procedure) {
        if (returning) {
            returning = false;
            opened = 0;
            ports(c);
        } else {
            RECK2_VISITED(frame, c.behavior);
            down = procedure;
        }
    }
};

// The child's side effects are complete. Unwind the suspended calls through the host.
#if defined(_MSC_VER)
__declspec(noinline)
#else
__attribute__((noinline, cold))
#endif
inline bool leave(Step& s, const Procedure* procedures) {
    Host& host = *s.frame.host;
    bool active = s.child == Limit ? host.never_ends(s.graph) : host.left(s.graph, s.child, s.opened, s.again);
    while (s.graph) {
        const Procedure& p = procedures[s.graph];
        s.graph = p.parent;
        active = host.left(s.graph, p.child, 0, active);
    }
    return active;
}

// The graph tree supplies the return addresses. Neither a region change nor descent into a child
// graph consumes C++ stack. A leave completes the innermost graph first, then each suspended call.
inline bool execute(const Frame& f, const Procedure* procedures, const Region* regions,
                    const Output* outputs, const Target* targets) {
    Step s{f, *static_cast<Work*>(f.work), at<Header>(f.s, HeaderAt), outputs, targets, f};
    const auto enter = [&] {
        s.work.begin(s.graph);
        s.child = s.work.pop(s.graph, f.limit);
    };
    enter();
    for (;;) {
        const Procedure& p = procedures[s.graph];
        if (s.child == Limit || s.header.changed) [[unlikely]]
            return leave(s, procedures);
        if (s.child == Tail) {
            s.again = s.work.tail(s.graph);
            if (!s.graph)
                return s.again;
            s.graph = p.parent;
            s.child = p.child;
            s.returning = true;
        } else {
            s.masks = &at<Graph>(f.s, p.masks);
            regions[p.first + s.child / RegionSize](s);
            if (s.down != Tail) {
                s.graph = s.down;
                s.down = Tail;
                enter();
            }
        }
    }
}

}  // namespace reck2::lean::native::regions
