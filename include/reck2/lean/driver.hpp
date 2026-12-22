#pragma once

// The driver (docs/spec/lean-code.md section 7): decides when a graph is
// compiled, installs what comes out, and goes on where an execution stopped.
// It is the graph executor of its interpreter, one per VM.
//
// A graph Execute from outside (a script by its host, any graph by a kernel)
// runs the instance installed for that graph; its sub-graphs run inside the
// same instance. Without an instance the driver makes one there and then;
// prepare() makes them for a batch of scripts before their phase.
//
// Nothing asks at run time whether an instance is still right. The state
// store says when a record's program part changes or a record goes
// (state::ChangeListener), and that takes effect at once: every instance that
// uses the record is taken out, so the graph has none until the driver makes
// it anew, and every Execute in progress on such an instance gets the
// driver as its continuation. Both only ever go that way; only the driver
// turns them back, by installing. The Execute then goes on in code of the
// graph as it is now, at the same place.
//
// The check mode, for tests: before and after every call the instance is
// compared with a new reading of its graph, and at the start of every
// outermost Execute the store with the module. A difference is one nobody
// notified, and is counted.

#include <cstdint>
#include <memory>
#include <span>
#include <vector>

#include "reck2/interp/interpreter.hpp"
#include "reck2/lean/cache.hpp"
#include "reck2/lean/executor.hpp"
#include "reck2/lean/source.hpp"
#include "reck2/program/ids.hpp"
#include "reck2/state/store.hpp"

namespace reck2::lean {

// Reads the graph, takes its code from the cache, which compiles it when it
// has none, and links it. `queued`: see read().
Instance instantiate(interp::Interpreter& interp, state::BehaviorRecord& graph,
                     std::span<state::BehaviorRecord* const> queued, const Options& options, Cache& cache);

struct Counts {
    std::uint64_t executes = 0;       // graph Executes from outside
    std::uint64_t batch = 0;          // instances made by prepare()
    std::uint64_t on_the_spot = 0;    // ... at an Execute that found none
    std::uint64_t stops = 0;          // ... to go on after a stop
    std::uint64_t taken_out = 0;      // instances a notification took out
    std::uint64_t disagreements = 0;  // of the check mode
};

class Driver final : public interp::GraphExecutor, public state::ChangeListener, private Checker {
public:
    // Becomes the interpreter's graph executor and its store's listener. The
    // cache is the host's and outlives the driver.
    Driver(interp::Interpreter& interp, Cache& cache, Options options = {});
    Driver(const Driver&) = delete;
    Driver& operator=(const Driver&) = delete;
    ~Driver();

    std::int32_t execute_graph(state::BehaviorRecord& graph) override;
    void prepare(std::span<const program::BehaviorId> scripts) override;
    void changed(std::span<const void* const> records) override;

    void set_check(bool on);
    const Counts& counts() const { return counts_; }
    std::uint64_t executes() const { return executor_.executes(); }  // graph Executes, those of sub-graphs too

private:
    void check(const Instance& instance) override;
    void check_store();
    const Instance& install(state::BehaviorRecord& graph, std::span<state::BehaviorRecord* const> queued);
    void take_out(std::unique_ptr<Instance>& instance);
    void go_on();

    interp::Interpreter& interp_;
    Cache& cache_;
    Options options_;
    Executor executor_;
    std::vector<std::unique_ptr<Instance>> instances_;  // by the graph's entry number; none: to be made
    std::vector<std::unique_ptr<Instance>> out_;        // taken out, but a frame may use them still
    Counts counts_;
    bool check_ = false;
    bool in_store_check_ = false;
};

}  // namespace reck2::lean
