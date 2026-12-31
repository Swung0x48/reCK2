#pragma once

// Runs the scripts of a context made of reCK2's classes (sdk/ck): the graphs on compiled code (lean/driver.hpp) that
// works on their own state (own/own_host.hpp), the blocks by their functions or, out of a body, by their kernels
// (kernels.hpp). A script that has printed code runs by that (use_printed). own/runner.hpp says what it owes the context.
//
//   const std::unique_ptr<GraphRunner> runner = make_runner(context, all, kernels);
//
// made before the first frame, and gone before the context's objects are.

#include <chrono>
#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "CKAll.h"

#include "reck2/blocks/changes.hpp"
#include "reck2/blocks/kernels.hpp"
#include "reck2/lean/cache.hpp"
#include "reck2/lean/driver.hpp"
#include "reck2/lean/native.hpp"
#include "reck2/own/engine.hpp"
#include "reck2/own/own_host.hpp"

namespace reck2::blocks {

struct Sites;
class Printed;

class GraphRunner : public own::ScriptRunner, public own::BlockCalls, public program::Watcher {
public:
    // `all`: the kernels of the build, by which it also knows the functions the block table names; `use`: whether bodies
    // call them.
    GraphRunner(CKContext& context, const std::vector<Kernel>& all, bool use);
    GraphRunner(const GraphRunner&) = delete;
    GraphRunner& operator=(const GraphRunner&) = delete;
    virtual ~GraphRunner();

    const Kernels* kernels() const { return kernels_ ? &*kernels_ : nullptr; }
    lean::Driver<own::OwnHost>& driver() { return driver_; }
    // How many different ones its graphs had so far (lean/cache.hpp).
    std::uint64_t structures() const { return cache_.compiles(); }

    using Instance = lean::Instance<own::OwnHost>;
    // The printed code of a script that was just packed, null without; if the runner is counted(), one that says all it
    // runs. shelf.hpp has one.
    // It may take sites out of `sites`: of the blocks that this code runs by a call.
    using FindPrinted = std::function<const lean::native::Code*(const Instance& script, Sites& sites, const std::string& name)>;
    // From the next prepare() on. Before the first frame. `again`: called before the scripts of wait() are asked for once
    // more.
    void use_printed(FindPrinted find, std::function<void()> again = [] {});
    // From FindPrinted, for a script it has nothing for: it is not to run before the host has chosen. ready() is false
    // then, each time after `find` was asked for these scripts again, as they are by then. One that is first seen within a
    // frame, because the frame itself made or edited it, runs interpreted to that frame's end.
    // Also, at any time, for one that runs interpreted and for which there is something by now: the next ready() asks for it.
    void wait(program::BehaviorId script);
    // The passes of the table, all or none: gives a line for every one that is refused, and then nothing is taken. Before the
    // first script is read; the table outlives the runner's frames.
    std::string use_passes(Changes& changes);
    const Changes* changes() const { return changes_; }  // null: it has none
    virtual bool counted() const { return false; }  // whether visited() does something
#ifdef RECK2_BEHAVIOR_DEBUG
    void verify_every(std::uint32_t n) {
        driver_.set_check(n);
        verify_every_ = n;
    }
    std::uint64_t link_checks() const { return link_checks_; }
    std::uint64_t link_differences() const { return link_differences_; }
    std::uint64_t ordinary_kernels() const { return ordinary_kernels_; }
#endif
    // For tests, before the first frame: printed code is left in the middle at every n-th return of a call or kernel, as
    // if somebody had written its state there; that of a counted build at its sites too, where it asks. 0: never.
    void force_leave_every(std::uint64_t n) { leave_every_ = n; }
    // The same, by an exception out of every n-th ordinary call whose block is done, so that it changes nothing: every system
    // has to find its way through the printed or stitched code to the guard.
    void force_fault_every(std::uint64_t n) { fault_every_ = n; }
    // What ran the Executes of the scripts that had printed code since then, those of one name together.
    struct Runs {
        lean::Ran first;
        lean::Ran edited;  // of a script that lost its code since, by an edit or a notice, whether it got some again or not
    };
    const std::map<std::string, Runs>& ran() const { return ran_; }
    // Executes of scripts that were left out while they slept, all together.
    std::uint64_t slept() const { return slept_; }
    // Printed code of a counted build runs this block or graph, by nothing the runner sees.
    virtual void visited(CKBehavior*) {}

    // own::ScriptRunner
    bool ready() override;
    void prepare() override;
    std::int32_t run(program::BehaviorId behavior, float delta) override;
    void touched(program::BehaviorId behavior) override;
    void at_rest(std::vector<program::BehaviorId>& scripts) const override;
    void put_to_rest(std::span<const program::BehaviorId> scripts) override;
    bool waits(program::BehaviorId script, own::Waiting& waiting) override;
    void slept(program::BehaviorId script, std::uint64_t turns) override;

    // own::BlockCalls
    Target target(own::Node& block) override;
    void call(const Target& block) override { execute(block); }
    bool run_kernel(const Target& block, lean::KernelResult& result) override;
    bool enter(const own::Node&) override { return true; }
    void leave() override {}
    std::int32_t limit() const override { return manager_.m_BehaviorMaxIteration; }
    void looped(const own::Node& graph) override;
    void made(std::chrono::nanoseconds time) override;
    const char* function_name(std::uint32_t number) const override;
    std::uint32_t stand_in(program::BehaviorId block) const override;

    // program::Watcher
    void edited(program::BehaviorId root) override {
        engine_.sleepers.wake(root);
        driver_.edited(root.index);
    }
    void freed(program::Ref entry) override;

protected:
    bool has_kernel(const Target& block) {
        return block.kernel && kernels_->ready(*static_cast<Kernels::Linked*>(block.kernel));
    }
    CKBehavior* object(program::BehaviorId behavior) const;

private:
    friend class Printed;

    // Where the Executes of a script are counted; null: none of that name had printed code.
    lean::Ran* ran_of(CKBehavior* script);
    // An Execute found no instance of this graph, as after an edit: the one it made is counted on.
    void ran_on_the_spot(own::Node& graph);

    struct Pass {
        StandIn by;
        std::uint32_t function;  // its number
        bool by_kernel;          // the block table knows it (BlockRow::stand_in)
    };
    // The pass that this block runs by; null: none.
    const Pass* pass_of(CKBehavior* block) const;
    // After a file: its scripts that a pass leaves out do not run even in the frame that loaded them.
    void file_loaded();
    // Whether a pass does it.
    bool leave_out(program::BehaviorId script);

    // Whether this graph and all that is on below it only wait.
    bool rests(const Instance& script, std::uint32_t procedure, own::Waiting& waiting) const;
    bool heard_elsewhere(const Instance& script, std::uint32_t procedure, const CKBeObject* owner) const;
    // An Execute of a block; what its function gives back.
    int execute(const Target& block);
    void count();

    // Only the table row is immutable. Read the current local parameter and its value on every check.
    mutable const lean::BlockRow* countdown_ = nullptr;

    CKContext& ck_;
    CKBehaviorManager& manager_;
    own::Engine& engine_;
    std::vector<Kernel> all_;
    std::optional<Kernels> kernels_;
    lean::Cache cache_;
    own::OwnHost host_;
    const Changes* changes_ = nullptr;
    std::vector<Pass> passes_;
    std::vector<LeaveOut> left_out_;
    std::function<void()> again_;
    std::vector<program::BehaviorId> waiting_;
    std::unique_ptr<Printed> printed_;  // before the driver, whose instances hold what it watches over
    lean::Driver<own::OwnHost> driver_;
    std::map<std::string, Runs> ran_;
    std::uint64_t leave_every_ = 0, fault_every_ = 0;
    std::uint64_t places_ = 0;  // where it could be left, so far; the same of faults
    std::uint64_t fault_places_ = 0;
    bool in_kernel_ = false;  // the call in progress is by a kernel, which says nothing of what it does to its block
    // Of the driver's counts, what the context's statistics have.
    std::uint64_t told_graphs_ = 0;
    std::uint64_t told_blocks_ = 0;
    std::uint64_t slept_ = 0;
#ifdef RECK2_BEHAVIOR_DEBUG
    std::uint32_t verify_every_ = 0, since_check_ = 0;
    std::uint64_t link_checks_ = 0, link_differences_ = 0, ordinary_kernels_ = 0;
#endif
};

// One that also says every run to the context's CKScriptProfile, if that wants runs counted (PerBehavior) by now.
std::unique_ptr<GraphRunner> make_runner(CKContext& context, const std::vector<Kernel>& all, bool use_kernels);

}  // namespace reck2::blocks
