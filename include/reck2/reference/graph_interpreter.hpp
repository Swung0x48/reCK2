#pragma once

// The reference interpreter: the graph part of CKBehavior::Execute
// (docs/notes/ck-scheduling.md section 2) as Ballanced writes it, walking the
// graph. It is what lean code is compared with, and only tests link it
// (target reck2_reference); no product runs a graph this way.

#include <cstdint>
#include <vector>

#include "reck2/interp/interpreter.hpp"
#include "reck2/state/store.hpp"

namespace reck2::reference {

class GraphInterpreter final : public interp::GraphExecutor {
public:
    explicit GraphInterpreter(interp::Interpreter& interp) : interp_(interp) {}

    std::int32_t execute_graph(state::BehaviorRecord& graph) override;

    std::uint64_t executes() const { return executes_; }

private:
    void check_ios_activation(state::BehaviorRecord& graph);
    void find_next_behaviors(state::BehaviorRecord& graph, const state::BehaviorRecord& beh);
    void check_behavior_activity(state::BehaviorRecord& graph);

    interp::Interpreter& interp_;
    std::uint64_t executes_ = 0;
    // Of check_ios_activation: kept for their memory only.
    std::vector<state::IoRecord*> sources_;
    std::vector<state::IoRecord*> targets_;
};

}  // namespace reck2::reference
