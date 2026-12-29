#pragma once

// Only indexed libraries use Frame::work. The engine owns the queues, port indexes and countdowns.
// A region runs one child. Its outputs point into ordered spans, so even a single very large fan-out
// does not make the function any larger.

#include <bit>
#include <cstdint>
#include <span>

#include "reck2/lean/native_steps.hpp"

namespace reck2::lean::native::regions {

using Index = std::uint32_t;
inline constexpr Index RegionSize = 128;
inline constexpr Index Tail = UINT32_MAX;
inline constexpr Index Limit = Tail - 1;

struct Target {
    enum Kind : Index { Want, Self, Delay } kind;
    Index number;  // child, output IO or link
    Index input;   // IO of Want
};

struct Output {
    Index first, end;  // targets
};

struct Child {
    Index ordinal, behavior, first;  // first output
};

class Work {
public:
    virtual void begin(Index graph) = 0;
    virtual Index pop(Index graph, std::int32_t limit) = 0;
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
};

struct Step {
    const Frame& frame;
    Work& work;
    Header& header;
    const Output* outputs;
    const Target* targets;
    Index graph = 0, child = 0, down = Tail;
    bool returning = false, again = false;
    std::uint64_t opened = 0;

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

    void call(const Child& c) {
        header.at = c.behavior;
        again = frame.host->call(c.behavior);
        ports(c);
    }

    void kernel(const Child& c) {
        header.at = c.behavior;
        opened = frame.host->kernel(c.behavior, again);
        if (!header.changed)
            for (auto bits = opened; bits; bits &= bits - 1)
                fire(c.first + static_cast<Index>(std::countr_zero(bits)));
    }

    void subgraph(const Child& c, Index procedure) {
        if (returning) {
            ports(c);
        } else {
            RECK2_VISITED(frame, c.behavior);
            down = procedure;
        }
    }
};

// The graph tree supplies the return addresses. Neither a region change nor descent into a child
// graph consumes C++ stack. A leave completes the innermost graph first, then each suspended call.
inline bool execute(const Frame& f, const Procedure* procedures, const Region* regions,
                    const Output* outputs, const Target* targets) {
    Step s{f, *static_cast<Work*>(f.work), at<Header>(f.s, HeaderAt), outputs, targets};
    s.work.begin(s.graph);
    for (;;) {
        const Procedure& p = procedures[s.graph];
        if (!s.returning)
            s.child = s.work.pop(s.graph, f.limit);
        if (s.child == Tail) {
            s.again = s.work.tail(s.graph);
        } else if (s.child == Limit) {
            s.again = f.host->never_ends(s.graph);
        } else {
            s.down = Tail;
            s.opened = 0;
            regions[p.first + s.child / RegionSize](s);
            s.returning = false;
            if (s.down != Tail) {
                s.graph = s.down;
                s.work.begin(s.graph);
                continue;
            }
            if (!s.header.changed)
                continue;
            s.again = f.host->left(s.graph, s.child, s.opened, s.again);
        }
        if (!s.graph)
            return s.again;
        s.graph = p.parent;
        s.child = p.child;
        s.returning = true;
    }
}

}  // namespace reck2::lean::native::regions
