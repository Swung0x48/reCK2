#pragma once

// The host that owns its scripts (lean/reader.hpp, executor.hpp and driver.hpp say what a host is): the program is the
// module, the state the records of Nodes, on which generic code and bodies work directly. What an Execute owes nobody
// is not made: the marks of links that fired, the order in which links wait, what ran in the last frame.

#include <bit>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

#include "reck2/lean/driver.hpp"
#include "reck2/lean/reader.hpp"
#include "reck2/own/nodes.hpp"
#include "reck2/program/flags.hpp"
#include "reck2/program/program.hpp"

namespace reck2::own {

// How blocks are called: the world's part of an Execute.
class BlockCalls {
public:
    // Where the function of a block is, found once per instance: an edit of the block makes a new one.
    struct Target {
        Node* node = nullptr;
        void* object = nullptr;
        const void* function = nullptr;
        void* kernel = nullptr;  // for run_kernel
    };
    virtual Target target(Node& block) = 0;
    // An Execute of the block, after which its ACTIVE says whether it runs on.
    virtual void call(const Target& block) = 0;
    // What Host::run_kernel gives (executor.hpp).
    virtual bool run_kernel(const Target& block, lean::KernelResult& result) = 0;
    // An Execute of a graph out of the one around it begins and ends; false: too many are nested, it does nothing.
    virtual bool enter(const Node& graph) = 0;
    virtual void leave() = 0;
    virtual std::int32_t limit() const = 0;
    // `graph` breaks off, it went round more often than limit().
    virtual void looped(const Node& /*graph*/) {}
    // Code for a graph was made, which took that long; whoever times scripts does not count it as theirs.
    virtual void made(std::chrono::nanoseconds) {}
    // The name of a function no prototype gives (program::Kernel::host); null: it has none.
    virtual const char* function_name(std::uint32_t number) const = 0;
    // The number of the function that a pass puts in the place of the block's own (blocks/changes.hpp); 0: none does.
    virtual std::uint32_t stand_in(program::BehaviorId /*block*/) const { return 0; }

protected:
    ~BlockCalls() = default;
};

// Its program half: all the front end needs.
class OwnGraph {
public:
    using Behavior = Node;
    using Io = Port;
    using Link = Arc;

    // `calls` names functions and has the passes; none: functions have their numbers only, and no pass is there.
    OwnGraph(const program::Module& m, const Nodes& nodes, const BlockCalls* calls = nullptr)
        : m_(m), nodes_(nodes), names_(calls) {}

    bool is_graph(const Behavior& b) const;
    std::int32_t priority(const Behavior& b) const;
    lean::Source::Function function(const Behavior& b) const;
    std::vector<Behavior*> children(const Behavior& b) const;
    std::vector<Link*> links(const Behavior& b) const;
    std::vector<Io*> outputs(const Behavior& b) const;
    std::vector<Link*> links(const Io& io) const;
    Behavior* owner(const Io& io) const;
    bool is_input(const Io& io) const;
    Io* start(const Link& l) const;
    Io* end(const Link& l) const;
    std::int16_t delay(const Link& l) const;

    static NodeShape shape(const Behavior& b) { return b.record->shape; }
    static std::uint32_t place(const Io& io, const Behavior& owner) { return owner.place(io.word); }
    static std::uint32_t place(const Link& l, const Behavior& graph) { return graph.place(l.down); }

protected:
    template <typename State, typename Id>
    std::vector<State*> all(const std::vector<Id>& ids) const;

    const program::Module& m_;
    const Nodes& nodes_;

private:
    lean::Source::Function stand_in(const program::Behavior& b, std::uint32_t number) const;

    const BlockCalls* names_;
};

using OwnReading = lean::Reading<OwnGraph>;

OwnReading read(const program::Module& m, const Nodes& nodes, Node& graph, std::span<Node* const> queued,
                lean::Options options);

class OwnHost : public OwnGraph {
public:
    using Id = program::BehaviorId;
    using Block = BlockCalls::Target;

    OwnHost(const program::Module& m, Nodes& nodes, BlockCalls& calls)
        : OwnGraph(m, nodes, &calls), own_(nodes), calls_(calls) {}

    static std::uint32_t flags(const Behavior& b) { return b.flags(); }
    static void add_flags(Behavior& b, std::uint32_t bits) { b.add_flags(bits); }
    static void drop_flags(Behavior& b, std::uint32_t bits) { b.drop_flags(bits); }
    static std::size_t slot(Id id) { return id.index; }
    static void set_on(Behavior& b, bool on) {
        if (b.bits.active.on() != on)
            b.bits.set_active(on);
    }
    static ChildMasks& masks(Behavior& graph) { return *graph.masks; }
    static const ChildMasks& masks(const Behavior& graph) { return *graph.masks; }
    static bool active(const Io& io) { return *io.word != 0; }
    static void set_active(Io& io, bool on) { io.set(on); }

    static bool any_input(const Behavior& graph, bool indexed = false) {
        if (indexed && graph.record->shape.inputs > SparseSet::Width)
            return !graph.index->inputs.empty();
        std::uint32_t any = 0;
        for (std::uint32_t i = 0; i < graph.record->shape.inputs; ++i)
            any |= *graph.port(i);
        return any != 0;
    }

    static void mark(const Link&, std::uint32_t) {}
    static void unmark(const Link&, std::uint32_t) {}
    static std::uint32_t marks(const Link& l) {
        return l.down->waiting ? program::link_old_flags::InDelayedList : 0;
    }
    static std::int16_t countdown(const Link& l) { return l.down->left; }
    // Not one that counts down already, by whatever somebody wrote into it: that goes the way of a longer delay.
    static bool pass_delayed(Link& l) {
        if (l.down->left > 1 || l.down->waiting)
            return false;
        l.down->left = 0;
        return true;
    }
    void queue_link(const Behavior& graph, Link& l) const;
    void walk_delayed(Behavior& graph, lean::Generic* work = nullptr) const;
    static bool any_delayed(const Behavior& graph);
    template <typename F>
    void each_delayed(const Behavior& graph, const F& f) const {
        graph.each_delay([&](std::uint32_t i) { f(static_cast<const Link*>(nodes_.find(graph.links[i]))); });
    }

    static void scanned(const Behavior&) {}
    static void clear_stack(Behavior& graph) { graph.stack.clear(); }
    static bool empty(const Behavior& graph) { return graph.stack.empty(); }
    const Behavior* top(const Behavior& graph) const { return find(graph.stack.back()); }
    static std::size_t child_number(const Behavior& b) {
        return std::size_t{b.bits.word_number()} * ChildMasks::Children + static_cast<std::size_t>(std::countr_zero(b.bits.active.mask));
    }
    static void pop(Behavior& graph) { graph.stack.pop_back(); }
    static void push(Behavior& graph, const Behavior& b) { graph.stack.push_back(b.id); }
    void insert(Behavior& graph, const Behavior& b, std::int32_t priority) const;
    std::vector<Behavior*> queued(const Behavior& graph) const;

    Block block(Behavior& b) { return calls_.target(b); }
    void call(const Block& b, const Behavior&) { calls_.call(b); }
    bool run_kernel(const Block& b, lean::KernelResult& result) { return calls_.run_kernel(b, result); }
    void dropped(const Behavior&) { calls_.leave(); }
    bool enter(const Behavior& graph) { return graph.id && calls_.enter(graph); }
    struct Timing {};
    static Timing timing() { return {}; }
    void leave(const Behavior&, const Behavior&, Timing) { calls_.leave(); }
    std::int32_t limit() const { return calls_.limit(); }
    void loop_limit_hit(const Behavior& graph) { calls_.looped(graph); }

    static Id id(const Behavior& b) { return b.id; }
    Behavior* find(Id id) const { return nodes_.kept(id); }
    static std::size_t slot(const Behavior& b) { return b.id.index; }
    static bool lives(const Behavior& b) { return static_cast<bool>(b.id); }
    std::size_t root(const Behavior& b) const { return m_.root_of(b.id).index; }
    static void look_anew() {}
    void made(std::chrono::nanoseconds time) { calls_.made(time); }
    struct Watch {  // the driver hears of every record
        Watch(lean::Driver<OwnHost>&, lean::Instance<OwnHost>&) {}
    };
    static void watch(const Behavior&, const Watch&) {}
    static void unwatch(const Behavior&, const Watch&) {}

    // The records of a script into its block, where its code's layout has them. Of a graph inside a script: nothing.
    void pack(const lean::Instance<OwnHost>& script);
    // Whether every graph with a body, or of a script without interpreted code every one, has its children's bits by the
    // numbers the body names them by. Not a child that
    // another graph lists too and has (nodes.hpp).
    static bool has_children(const lean::Instance<OwnHost>& script);

    static bool any_child(const Behavior& graph);
    static void index(const lean::Instance<OwnHost>& in, lean::LinkedBody<OwnHost>& linked);
    void scan(const lean::Instance<OwnHost>& in, lean::LinkedBody<OwnHost>& linked, Behavior& graph, lean::Generic* work,
              bool body = false) const;
    static lean::GenericIndex::Target::Segment output_segment(const lean::GenericIndex& index, const Node& child) {
        const auto& segments = index.targets.at(&child).segments;
        const auto& open = child.index->outputs;
        return open.empty() ? segments.back() : segments[open.first()];
    }
    static bool ready(const lean::Instance<OwnHost>& in, const lean::LinkedBody<OwnHost>& linked);

private:
    Nodes& own_;
    BlockCalls& calls_;
};

}  // namespace reck2::own
