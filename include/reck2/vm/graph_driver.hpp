#pragma once

// Runs the graphs of one VM on compiled code (lean/driver.hpp) that works on the scripts' own state (own/own_host.hpp).
// It is the interpreter's graph executor, and hears what happens to the scripts: from the module what changes in the
// program, from the store which scripts there are and who reads or writes scheduling state. Blocks run as the
// interpreter's kernels.

#include <cstdint>

#include "reck2/interp/interpreter.hpp"
#include "reck2/lean/cache.hpp"
#include "reck2/lean/driver.hpp"
#include "reck2/own/own_host.hpp"
#include "reck2/program/program.hpp"
#include "reck2/state/store.hpp"

namespace reck2::vm {

class GraphDriver : public interp::GraphExecutor,
                    public state::ChangeListener,
                    public program::Watcher,
                    public own::BlockCalls {
public:
    // Becomes the interpreter's graph executor, its store's listener and the module's watcher.
    GraphDriver(program::Module& m, interp::Interpreter& interp, lean::Cache& cache, lean::Options options = {});
    GraphDriver(const GraphDriver&) = delete;
    GraphDriver& operator=(const GraphDriver&) = delete;
    virtual ~GraphDriver();

    const lean::Counts& counts() const { return driver_.counts(); }
    const lean::Generic& generic() const { return driver_.generic(); }
    const lean::Calls& calls() const { return driver_.calls(); }
    std::uint64_t executes() const { return driver_.executes(); }
    // The instance the graph has now, for reports; none: nullptr.
    const lean::Instance<own::OwnHost>* instance(program::BehaviorId graph) const;
    void set_check(bool on) { driver_.set_check(on ? 1 : 0); }
    void set_leave_every(std::uint64_t n) { driver_.set_leave_every(n); }  // Executor::set_leave_every
    lean::Driver<own::OwnHost>& driver() { return driver_; }

    // interp::GraphExecutor
    std::int32_t execute_graph(state::BehaviorRecord& graph) override;
    void prepare() override { driver_.prepare(); }

    // state::ChangeListener
    void added(program::BehaviorId script) override { driver_.added(script); }
    void touched(program::Ref entry, program::BehaviorId owner) override;
    void reading(program::Ref entry) override;

    // program::Watcher
    void edited(program::BehaviorId root) override { driver_.edited(root.index); }
    void freed(program::Ref entry) override;

    // own::BlockCalls
    Target target(own::Node& block) override;
    void call(const Target& block) override;
    bool run_kernel(const Target&, lean::KernelResult&) override { return false; }  // a recorded call opens the ports
    bool enter(const own::Node&) override { return interp_.nest(); }
    void leave() override { interp_.leave(); }
    std::int32_t limit() const override { return interp_.max_iterations(); }
    const char* function_name(std::uint32_t number) const override { return interp_.kernels().host_name(number); }

private:
    // The state of an entry, as the driver knows it; nullptr: of none, or it has none.
    const void* state_of(program::Ref entry) const;
    void show_lists(program::BehaviorId graph);

    program::Module& m_;
    interp::Interpreter& interp_;
    own::Nodes& nodes_;
    own::OwnHost host_;
    lean::Driver<own::OwnHost> driver_;
};

}  // namespace reck2::vm
