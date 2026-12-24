#pragma once

// What runs a script but its graphs (docs/notes/ck-scheduling.md section 2;
// spec docs/spec/graph-bytecode.md section 8.4): CKBehavior::Execute's common
// part, a block's function, the scheduler's steps on the delayed list and the
// stack, activation, reset and the frame's bookkeeping, on the state in a
// state store exactly as Ballanced's CKBehavior does; each function names the
// CK method it follows. The program module is source code only: a graph runs
// in a GraphExecutor, which is the lean driver (reck2/lean/driver.hpp) in the
// product and the reference interpreter (reck2/reference) in tests.
//
// One Interpreter per VM; it holds no global state. It executes one root
// script at a time; which scripts run in a frame and in what order (the
// object list, its order, the activation pass over all objects) is the
// behaviour manager's (manager.hpp). The scene descriptors, callbacks and
// messages are not here.
//
// What CK leaves undefined is defined here, and listed in the spec:
// - a stale handle in a list (CK clears references when it deletes an
//   object), or an entry the store was not synced with after the edit that
//   created it (a caller error): reads see all state bits clear, writes to
//   it are dropped; such a link is passed over as CK passes over a NULL one,
//   and such a behaviour is never queued and never executed (execute returns
//   Ok and does nothing). Entries outside every walk have state and run as
//   in CK (spec sections 8.1 and 9), except for the bound below;
// - an edit the store was not synced with (a caller error): the scheduler
//   follows the program as of the last sync;
// - the iterator stack has no capacity: it grows as needed. CK's buffer
//   m_BehaviorIterators holds as many entries as the graph had children at
//   a CheckIOsActivation (it only grows), and FindNextBehaviorsToExecute
//   inserts without a bound check (CKBehavior.cpp, both functions).
//   The children present at that CheckIOsActivation never exceed it
//   (RESERVED0 keeps each on the stack once); children added later and
//   queued non-children can make the stack deeper, and CK then writes
//   past the buffer;
// - a behaviour whose USEFUNCTION flag disagrees with its kind: a function
//   block without USEFUNCTION runs as a graph without graph data (CK
//   dereferences NULL) and does nothing; a graph with USEFUNCTION runs as a
//   block without a function (GenericError, ACTIVE kept), as CK does;
// - Execute calls nested more than 1024 deep (a cycle of children that
//   never ends; CK recurses until the stack overflows): the deeper call does
//   nothing and returns Ok. A re-entrant Execute that ends (a graph reached
//   again through its children, or a script run by a block of its own) runs
//   as in CK: the inner call rebuilds the shared iterator stack;
// - reset reaches each behaviour once per call (CK recurses into a cycle of
//   children until the stack overflows; a behaviour reached twice without a
//   cycle ends the same either way);
// - a kernel must not fault or throw. CK on MSVC wraps the block function
//   in __try/__except and turns an SEH exception into CKBR_OK
//   (CKBehavior::ExecuteFunction); that is not done here. A null function
//   in the registry counts as no function.

#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

#include "reck2/interp/kernel.hpp"
#include "reck2/program/ids.hpp"
#include "reck2/program/program.hpp"
#include "reck2/state/store.hpp"
#include "reck2/value/types.hpp"
#include "reck2/value/values.hpp"

namespace reck2::interp {

// CKBehaviorManager's default m_BehaviorMaxIteration (CKBehaviorManager.cpp).
inline constexpr std::int32_t DefaultMaxIterations = 8000;

// Runs the graph part of CKBehavior::Execute (2.1), from the scan to
// CheckBehaviorActivity, and gives its return value.
class GraphExecutor {
public:
    virtual std::int32_t execute_graph(state::BehaviorRecord& graph) = 0;
    // Scripts are about to run: the time to make what new or changed ones need.
    virtual void prepare() {}

protected:
    ~GraphExecutor() = default;
};

class Interpreter {
public:
    Interpreter(const program::Module& m, state::Store& store, const value::TypeRegistry& types,
                KernelRegistry& kernels)
        : m_(m), store_(store), values_(m, store, types), kernels_(kernels) {}

    // Who runs the graphs; without one a graph's Execute gives GenericError
    // and does nothing. It outlives its use here.
    void set_graph_executor(GraphExecutor* graphs) { graphs_ = graphs; }
    // Before a script phase.
    void prepare() {
        if (graphs_)
            graphs_->prepare();
    }

    const program::Module& module() const { return m_; }
    state::Store& store() { return store_; }
    value::Values& values() { return values_; }
    const KernelRegistry& kernels() const { return kernels_; }

    // The shared CKBehaviorContext: DeltaTime (set once per frame by
    // CKBehaviorManager::Execute, read by every block) and a host pointer for
    // the kernels.
    void set_delta_time(float delta) { delta_time_ = delta; }
    float delta_time() const { return delta_time_; }
    void set_host(void* host) { host_ = host; }
    void* host() const { return host_; }

    // CKBehaviorManager::SetBehaviorMaxIteration: a graph Execute stops after
    // max + 1 pops.
    void set_max_iterations(std::int32_t max) { max_iterations_ = max; }
    std::int32_t max_iterations() const { return max_iterations_; }

    // CKBehaviorManager::PreProcess: clears EXECUTEDLASTFRAME on the
    // behaviours executed since the last call, and forgets them.
    void begin_frame();

    // CKBehavior::Execute: runs a function block's kernel, or one pass of a
    // graph. Returns the kernel's value for a block, Ok or InfiniteLoop for a
    // graph. It does not look at ACTIVE: CKBeObject::ExecuteBehaviors only
    // executes a script that is_active, and the caller does that check.
    std::int32_t execute(program::BehaviorId b);

    // CKBehavior::IsActive.
    bool is_active(program::BehaviorId b) const;

    // CKBehavior::Activate(active, reset): resets when `reset` or the whole
    // flag word (program and state bits) is 0, then sets or clears ACTIVE.
    void activate(program::BehaviorId b, bool active, bool reset);

    // CKBehavior::Reset.
    void reset(program::BehaviorId b);

    // The flag part of CKScene::ActivateScript on the current scene: a script
    // (SCRIPT flag) asks to be activated (with or without reset) or
    // deactivated at the next frame's activation pass. Adding the owner to
    // the object list, the scene descriptor and the ACTIVATESCRIPT /
    // DEACTIVATESCRIPT callbacks are the world's.
    void request_activation(program::BehaviorId script, bool activate, bool reset);

    // The activation pass of CKBehaviorManager::Execute for one script: when
    // ACTIVATENEXTFRAME or DEACTIVATENEXTFRAME is set, Activate with them and
    // clear the three next-frame flags. Returns whether it did.
    bool apply_next_frame(program::BehaviorId script);

    // CKBehavior::ResetExecutionTime: clears EXECUTEDLASTFRAME on the
    // behaviour and its sub-behaviours, without touching the executed list.
    void reset_execution_time(program::BehaviorId b);

    // The steps of a graph Execute that its executor does not spell out
    // itself, on records.
    //
    // The lines every Execute begins with: the executed list and the depth;
    // false: too deep, it does nothing. leave() ends an Execute that began.
    bool enter(state::BehaviorRecord& b);
    void leave() { --depth_; }
    // The depth alone.
    bool nest() {
        if (depth_ >= MaxExecuteDepth)
            return false;
        ++depth_;
        return true;
    }
    // Execute of a block whose function is known, and of any behaviour.
    std::int32_t execute_block(state::BehaviorRecord& b, const KernelFn& function);
    std::int32_t execute(state::BehaviorRecord& b);
    // Where the function a block holds is, for as long as the kernel registry
    // lives; an empty one when none is registered, or the block has none.
    const KernelFn* function_of(const state::BehaviorRecord& b);
    // The delayed branch of a firing link (2.6).
    void queue_link(state::BehaviorState& graph, state::LinkRecord& link);
    // The delayed-list half of CheckBehaviorActivity (2.5).
    void walk_delayed(state::BehaviorState& graph);
    // The stack insertion of FindNextBehaviorsToExecute (2.3).
    void insert_queued(state::BehaviorState& graph, program::BehaviorId b, std::int32_t priority);

private:
    friend class BlockContext;

    // Nested Execute calls deeper than this do nothing. CK has no limit and
    // overflows the stack on a cycle of children that never ends; real graphs
    // nest a few dozen levels at most.
    static constexpr std::size_t MaxExecuteDepth = 1024;

    std::uint32_t state_flags(program::BehaviorId b) const;
    bool io_active(program::IoId io) const;
    void set_io_active(program::IoId io, bool active);

    std::int32_t run_function(state::BehaviorRecord& b, const KernelFn& function);
    void reset_once(program::BehaviorId b, std::vector<bool>& reached);
    void reset_execution_time_once(program::BehaviorId b, std::vector<bool>& reached);

    const program::Module& m_;
    state::Store& store_;
    value::Values values_;
    KernelRegistry& kernels_;
    // function_of by a prototype import's entry number, null until asked for.
    // An import is never freed.
    std::vector<const KernelFn*> prototype_functions_;

    float delta_time_ = 0.0f;
    void* host_ = nullptr;
    std::int32_t max_iterations_ = DefaultMaxIterations;
    std::vector<program::BehaviorId> executed_;   // CKBehaviorManager::m_Behaviors
    std::size_t depth_ = 0;                       // nested Execute calls in progress
    GraphExecutor* graphs_ = nullptr;
};

// What a kernel can do with its block while it runs: the CKBehavior calls a
// building block makes on itself, by position, with CK's return values. The
// wrappers follow CKBehavior.cpp; a position out of range does what CK does
// for it (nothing, FALSE, NULL or CKERR_INVALIDPARAMETER).
class BlockContext {
public:
    BlockContext(Interpreter& interp, program::BehaviorId block) : interp_(interp), block_(block) {}

    program::BehaviorId block() const { return block_; }
    Interpreter& interpreter() { return interp_; }
    value::Values& values() { return interp_.values(); }
    float delta_time() const { return interp_.delta_time(); }
    void* host() const { return interp_.host(); }

    // Entries by position (CKBehavior::GetInput, GetOutput,
    // GetInputParameter, GetOutputParameter, GetLocalParameter); empty when
    // out of range.
    program::IoId input(std::int32_t pos) const;
    program::IoId output(std::int32_t pos) const;
    program::ParamInId input_param(std::int32_t pos) const;
    program::ParamId output_param(std::int32_t pos) const;
    program::ParamId local_param(std::int32_t pos) const;
    std::int32_t input_count() const;
    std::int32_t output_count() const;

    // CKBehavior::IsInputActive, ActivateInput, IsOutputActive, ActivateOutput.
    bool is_input_active(std::int32_t pos) const;
    void activate_input(std::int32_t pos, bool active = true);
    bool is_output_active(std::int32_t pos) const;
    void activate_output(std::int32_t pos, bool active = true);

    // CKBehavior::GetInputParameterReadDataPtr, GetInputParameterValue,
    // IsInputParameterEnabled, EnableInputParameter.
    std::span<const std::uint8_t> read_input(std::int32_t pos);
    value::Result get_input_value(std::int32_t pos, std::span<std::uint8_t> buf);
    bool is_input_param_enabled(std::int32_t pos) const;
    void enable_input_param(std::int32_t pos, bool enable = true);

    // CKBehavior::GetOutputParameterValue, SetOutputParameterValue,
    // GetOutputParameterWriteDataPtr, IsOutputParameterEnabled,
    // EnableOutputParameter.
    value::Result get_output_value(std::int32_t pos, std::span<std::uint8_t> buf);
    value::Result set_output_value(std::int32_t pos, const std::uint8_t* buf, std::int32_t size);
    std::span<std::uint8_t> output_write_ptr(std::int32_t pos);
    bool is_output_param_enabled(std::int32_t pos) const;
    void enable_output_param(std::int32_t pos, bool enable = true);

    // CKBehavior::GetLocalParameterValue, SetLocalParameterValue,
    // GetLocalParameterWriteDataPtr, GetLocalParameterReadDataPtr.
    value::Result get_local_value(std::int32_t pos, std::span<std::uint8_t> buf);
    value::Result set_local_value(std::int32_t pos, const std::uint8_t* buf, std::int32_t size);
    std::span<std::uint8_t> local_write_ptr(std::int32_t pos);
    std::span<const std::uint8_t> local_read(std::int32_t pos);

private:
    const program::Behavior& self() const;

    Interpreter& interp_;
    program::BehaviorId block_;
};

}  // namespace reck2::interp
