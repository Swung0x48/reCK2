#pragma once

// Runs the scripts of a context made of reCK2's classes (sdk/ck): the graphs on compiled code (lean/driver.hpp) that
// works on their own state (own/own_host.hpp), the blocks by their functions or, out of a body, by their kernels
// (kernels.hpp). own/runner.hpp says what it owes the context.
//
//   const std::unique_ptr<GraphRunner> runner = make_runner(context, all, kernels);
//
// made before the first frame, and gone before the context's objects are.

#include <chrono>
#include <cstdint>
#include <memory>
#include <optional>
#include <vector>

#include "CKAll.h"

#include "reck2/blocks/kernels.hpp"
#include "reck2/lean/cache.hpp"
#include "reck2/lean/driver.hpp"
#include "reck2/own/engine.hpp"
#include "reck2/own/own_host.hpp"

namespace reck2::blocks {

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

    // own::ScriptRunner
    void prepare() override;
    std::int32_t run(program::BehaviorId behavior, float delta) override;
    void touched(program::BehaviorId behavior) override;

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

    // program::Watcher
    void edited(program::BehaviorId root) override { driver_.edited(root.index); }
    void freed(program::Ref entry) override;

protected:
    // The behaviour of run() is about to run. Those inside it come by call, run_kernel and enter.
    virtual void ran(CKBehavior*) {}

    bool has_kernel(const Target& block) {
        return block.kernel && kernels_->ready(*static_cast<Kernels::Linked*>(block.kernel));
    }
    CKBehavior* object(const own::Node& node) const;

private:
    // An Execute of a block; what its function gives back.
    int execute(const Target& block);
    void count();

    CKContext& ck_;
    CKBehaviorManager& manager_;
    own::Engine& engine_;
    std::vector<Kernel> all_;
    std::optional<Kernels> kernels_;
    lean::Cache cache_;
    own::OwnHost host_;
    lean::Driver<own::OwnHost> driver_;
    bool in_kernel_ = false;     // the call in progress is by a kernel, which says nothing of what it does to its block
    std::uint64_t told_[2] = {};  // of the driver's counts, what the context's statistics have: graphs, blocks
};

// One that also says every run to the context's CKScriptProfile, if that wants runs counted (PerBehavior) by now.
std::unique_ptr<GraphRunner> make_runner(CKContext& context, const std::vector<Kernel>& all, bool use_kernels);

}  // namespace reck2::blocks
