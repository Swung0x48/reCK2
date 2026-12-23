#pragma once

// The driver (docs/spec/lean-code.md section 7): decides when a graph is
// compiled, installs what comes out, and goes on where an execution stopped.
// It is the graph executor of its interpreter, one per VM.
//
// A graph Execute from outside (a script by its host, any graph by a kernel)
// runs the instance installed for that graph; its sub-graphs run inside the
// same instance. The driver notes the scripts the store registers and the
// graphs whose instance goes, and prepare() makes theirs in a batch before a
// script phase. A graph that still has none is given one there and then.
//
// Nothing asks at run time whether an instance is still right. The state
// store says when a record's program part changes or a record goes
// (state::ChangeListener), and that takes effect at once: every instance that
// uses the record is taken out, so the graph has none until the driver makes
// it anew, and every Execute in progress on such an instance gets the driver
// as its continuation. Both only ever go that way; only the driver turns them
// back, by installing. The Execute then goes on in code of the graph as it is
// now, at the same place.
//
// An instance keeps where its graphs stand and may owe the store
// (executor.hpp), so a write or a read of a record by anyone else is news to
// the instance that holds it. Two instances can hold the same record (a kernel
// executes a graph inside a script, a link leads into another script): then
// only the one around the other keeps anything (Instance::shared). An Execute
// inside another one runs the generic code.
//
// The check mode, for tests: at the start of every Execute from outside and
// before and after every call the instance is compared with a new reading of
// its graph's records, and at the start of every outermost Execute the records
// with the module; at every start of a body its Rest with a look at the store.
// A difference is one nobody notified, and is counted.

#include <cstdint>
#include <memory>
#include <span>
#include <unordered_map>
#include <vector>

#include "reck2/interp/interpreter.hpp"
#include "reck2/lean/cache.hpp"
#include "reck2/lean/executor.hpp"
#include "reck2/lean/source.hpp"
#include "reck2/program/ids.hpp"
#include "reck2/state/store.hpp"

namespace reck2::lean {

struct Counts {
    std::uint64_t executes = 0;       // graph Executes from outside
    std::uint64_t batch = 0;          // instances made by prepare()
    std::uint64_t on_the_spot = 0;    // ... at an Execute that found none
    std::uint64_t stops = 0;          // ... to go on after a stop
    std::uint64_t taken_out = 0;      // instances a notification took out
    std::uint64_t disagreements = 0;  // of the check mode
};

class Driver final : public interp::GraphExecutor, public state::ChangeListener {
public:
    // Becomes the interpreter's graph executor and its store's listener. The
    // cache is the host's and outlives the driver.
    Driver(interp::Interpreter& interp, Cache& cache, Options options = {});
    Driver(const Driver&) = delete;
    Driver& operator=(const Driver&) = delete;
    ~Driver();

    std::int32_t execute_graph(state::BehaviorRecord& graph) override;
    void prepare() override;
    void added(program::BehaviorId script) override;
    void changed(std::span<const void* const> records) override;
    void touched(const void* record, const state::BehaviorRecord* owner) override;
    void reading(const void* record) override;

    void set_check(bool on);
    void set_leave_every(std::uint64_t n) { executor_.set_leave_every(n); }  // see there
    const Counts& counts() const { return counts_; }
    const Generic& generic() const { return executor_.generic(); }
    // The instance the graph has now, for reports; none: nullptr.
    const Instance* instance(program::BehaviorId graph) const;
    std::uint64_t executes() const { return executor_.executes(); }  // graph Executes, those of sub-graphs too

private:
    void check(const Instance& instance);
    void check_store();
    Instance& install(state::BehaviorRecord& graph, std::span<state::BehaviorRecord* const> queued);
    void take_out(std::unique_ptr<Instance>& instance);
    void hold(Instance& instance);
    void let_go(const Instance& instance);
    void forget_holders(const void* record, const Instance* but);
    bool called(const void* record) const;
    void go_on();

    interp::Interpreter& interp_;
    Cache& cache_;
    Options options_;
    Executor executor_;
    std::vector<std::unique_ptr<Instance>> instances_;  // by the graph's entry number; none: to be made
    std::vector<std::unique_ptr<Instance>> out_;        // taken out, but a frame may use them still
    // Whose instance has code for a behaviour that was only on the stack: for
    // the rest of that Execute.
    std::vector<std::uint32_t> passing_;
    std::unordered_multimap<const void*, Instance*> holders_;  // of each record, among instances_
    std::vector<program::BehaviorId> to_make_;          // for the next prepare()
    Counts counts_;
    bool check_ = false;
    bool in_store_check_ = false;
};

}  // namespace reck2::lean
