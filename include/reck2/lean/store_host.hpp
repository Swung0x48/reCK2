#pragma once

// The state store as a host of lean code (reader.hpp, executor.hpp and
// driver.hpp say what a host is): the graph is read from the store's records,
// which hold the program as CK's objects do (addresses instead of handles),
// the state is the records', and what the scheduler does not spell out is the
// interpreter's.

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <span>
#include <utility>
#include <vector>

#include "reck2/interp/interpreter.hpp"
#include "reck2/lean/cache.hpp"
#include "reck2/lean/driver.hpp"
#include "reck2/lean/reader.hpp"
#include "reck2/program/flags.hpp"
#include "reck2/program/ids.hpp"
#include "reck2/state/store.hpp"

namespace reck2::lean {

// Its program half: all the front end needs.
class StoreGraph {
public:
    using Behavior = state::BehaviorRecord;
    using Io = state::IoRecord;
    using Link = state::LinkRecord;

    // The module names the prototypes, the registry the host functions; none:
    // those have their numbers only.
    explicit StoreGraph(const program::Module& m, const interp::KernelRegistry* functions = nullptr)
        : m_(m), functions_(functions) {}

    static bool is_graph(const Behavior& b) { return b.runs == state::Runs::Graph; }
    static std::int32_t priority(const Behavior& b) { return b.priority; }
    Source::Function function(const Behavior& b) const;
    static const auto& children(const Behavior& b) { return b.children; }
    static const auto& links(const Behavior& b) { return b.links; }
    static const auto& outputs(const Behavior& b) { return b.outputs; }
    static const auto& links(const Io& io) { return io.links; }
    static Behavior* owner(const Io& io) { return io.owner; }
    static bool is_input(const Io& io) { return io.input; }
    static Io* start(const Link& l) { return l.start; }
    static Io* end(const Link& l) { return l.end; }
    static std::int16_t delay(const Link& l) { return l.initial_delay; }

private:
    const program::Module& m_;
    const interp::KernelRegistry* functions_;
};

using StoreReading = Reading<StoreGraph>;

StoreReading read(const program::Module& m, state::BehaviorRecord& graph,
                  std::span<state::BehaviorRecord* const> queued, Options options);

class StoreHost : public StoreGraph {
public:
    using Id = program::BehaviorId;
    struct Block {
        Behavior* behavior = nullptr;
        const interp::KernelFn* function = nullptr;
    };

    explicit StoreHost(interp::Interpreter& interp) : StoreGraph(interp.module(), &interp.kernels()), interp_(interp) {}

    static std::uint32_t flags(const Behavior& b) { return b.flags(); }
    static void add_flags(Behavior& b, std::uint32_t bits) { b.flags() |= bits; }
    static void drop_flags(Behavior& b, std::uint32_t bits) { b.flags() &= ~bits; }
    static bool active(const Io& io) { return (*io.port & program::object_flags::IoActive) != 0; }
    static void set_active(Io& io, bool on) {
        if (on)
            *io.port |= program::object_flags::IoActive;
        else
            *io.port &= ~program::object_flags::IoActive;
    }
    static void mark(Link& l, std::uint32_t bits) { l.triggered |= bits; }
    static void unmark(Link& l, std::uint32_t bits) { l.triggered &= ~bits; }
    void queue_link(Behavior& graph, Link& l) { interp_.queue_link(graph, l); }
    void walk_delayed(Behavior& graph);
    static bool any_delayed(const Behavior& graph) { return !graph.delayed.empty(); }
    static std::uint32_t marks(const Link& l) { return l.state().old_flags; }
    static std::int16_t countdown(const Link& l) { return l.down->left; }
    static void pass_delayed(Link& l) { l.down->left = 0; }
    template <typename F>
    void each_delayed(const Behavior& graph, const F& f) const {
        for (const program::LinkId l : graph.delayed)
            f(std::as_const(interp_.store()).link(l));
    }

    static void scanned(const Behavior&) {}
    static void clear_stack(Behavior& graph) { graph.stack.clear(); }
    static bool empty(const Behavior& graph) { return graph.stack.empty(); }
    static bool on_top(const Behavior& graph, const Behavior& b) { return graph.stack.back() == b.id; }
    static void pop(Behavior& graph) { graph.stack.pop_back(); }
    static void push(Behavior& graph, const Behavior& b) { graph.stack.push_back(b.id); }
    void insert(Behavior& graph, const Behavior& b, std::int32_t priority) {
        interp_.insert_queued(graph, b.id, priority);
    }
    std::vector<Behavior*> queued(const Behavior& graph);

    Block block(Behavior& b) { return {&b, interp_.function_of(b)}; }
    void call(const Block& b, const Behavior&) { interp_.execute_block(*b.behavior, *b.function); }
    static bool run_kernel(const Block&, KernelResult&) { return false; }  // a recorded call opens the ports
    static void dropped(const Behavior&) {}
    bool enter(Behavior& graph) { return interp_.enter(graph); }
    struct Timing {};
    static Timing timing() { return {}; }
    void leave(const Behavior&, const Behavior&, Timing) { interp_.leave(); }
    std::int32_t limit() const { return interp_.max_iterations(); }
    static void loop_limit_hit(const Behavior&) {}  // WarnInfiniteLoop prints a console line

    static Id id(const Behavior& b) { return b.id; }
    Behavior* find(Id id) const { return interp_.store().behavior(id); }
    static std::size_t slot(const Behavior& b) { return b.id.index; }
    static bool lives(const Behavior& b) { return static_cast<bool>(b.id); }
    static void look_anew() {}  // it remembers nothing
    static void made(std::chrono::nanoseconds) {}
    struct Watch {  // the store tells of every record (StoreDriver)
        Watch(Driver<StoreHost>&, Instance<StoreHost>&) {}
    };
    static void watch(const Behavior&, const Watch&) {}
    static void unwatch(const Behavior&, const Watch&) {}

private:
    interp::Interpreter& interp_;
};

// The driver of one VM: the graph executor of its interpreter, told by the
// store which scripts there are and what changes in the records. Its check
// mode also compares, at the start of every outermost Execute, the records
// with the module.
class StoreDriver final : public interp::GraphExecutor, public state::ChangeListener {
public:
    // Becomes the interpreter's graph executor and its store's listener.
    StoreDriver(interp::Interpreter& interp, Cache& cache, Options options = {});
    StoreDriver(const StoreDriver&) = delete;
    StoreDriver& operator=(const StoreDriver&) = delete;
    ~StoreDriver();

    std::int32_t execute_graph(state::BehaviorRecord& graph) override;
    void prepare() override { driver_.prepare(); }
    void added(program::BehaviorId script) override { driver_.added(script); }
    void changed(std::span<const void* const> records) override;
    void touched(const void* record, const state::BehaviorRecord* owner) override { driver_.touched(record, owner); }
    void reading(const void* record) override;

    void set_check(bool on);
    void set_leave_every(std::uint64_t n) { driver_.set_leave_every(n); }  // Executor::set_leave_every
    const Counts& counts() const { return driver_.counts(); }
    const Generic& generic() const { return driver_.generic(); }
    const Calls& calls() const { return driver_.calls(); }
    // The instance the graph has now, for reports; none: nullptr.
    const Instance<StoreHost>* instance(program::BehaviorId graph) const;
    std::uint64_t executes() const { return driver_.executes(); }

private:
    interp::Interpreter& interp_;
    StoreHost host_;
    Driver<StoreHost> driver_;
    bool check_ = false;
    bool in_store_check_ = false;
};

}  // namespace reck2::lean
