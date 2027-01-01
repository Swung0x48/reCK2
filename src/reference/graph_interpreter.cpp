#include "reck2/reference/graph_interpreter.hpp"

#include <cstddef>

#include "reck2/program/flags.hpp"

namespace reck2::reference {

using program::BehaviorId;
namespace bf = program::behavior_flags;
namespace of = program::object_flags;
namespace lf = program::link_old_flags;

namespace {

// CKBehavior::ModifyFlags, on the state bits.
void modify(state::BehaviorRecord& s, std::uint32_t add, std::uint32_t remove) {
    s.set_flags(((s.flags() | add) & ~remove) & bf::StateMask);
}

// CKBehaviorIO::Activate.
void switch_on(state::IoRecord& io) {
    state::write(io.port->word, io.flags() | of::IoActive);
}

}  // namespace

// The graph part of CKBehavior::Execute (2.1, 2.4).
std::int32_t GraphInterpreter::execute_graph(state::BehaviorRecord& graph) {
    ++executes_;
    check_ios_activation(graph);
    std::int32_t pops = 0;
    const std::int32_t limit = interp_.max_iterations();  // CK takes it once per Execute
    std::int32_t ret = interp::block_result::Ok;
    // The stack lives in the store: a loop-limit break leaves the rest of
    // it there (2.4), and a nested Execute may touch it.
    while (!graph.stack.empty()) {
        if (pops > limit) {
            ret = interp::block_result::InfiniteLoop;  // WarnInfiniteLoop prints a console line
            break;
        }
        ++pops;
        const BehaviorId sub = graph.stack.back();
        graph.stack.pop_back();
        state::BehaviorRecord* s = interp_.store().behavior(sub);
        if (!s)
            continue;
        modify(*s, 0, bf::Reserved0);
        interp_.execute(*s);  // return value ignored; runs whatever its ACTIVE is now
        if (s->id == sub)  // the block may have freed itself
            find_next_behaviors(graph, *s);
    }
    check_behavior_activity(graph);
    return ret;
}

// CKBehavior::CheckIOsActivation (2.2).
void GraphInterpreter::check_ios_activation(state::BehaviorRecord& graph) {
    sources_.clear();
    targets_.clear();
    for (state::LinkRecord* link : graph.links) {
        link->triggered &= ~lf::TriggeredThisFrame;
        if (!link->start || (link->start->flags() & of::IoActive) == 0)
            continue;
        sources_.push_back(link->start);
        link->triggered |= lf::TriggeredThisFrame;
        if (link->initial_delay != 0)
            interp_.queue_link(graph, *link);
        else if (link->end)
            targets_.push_back(link->end);
    }
    // All sources first, then all targets.
    for (state::IoRecord* io : sources_)
        state::write(io->port->word, io->flags() & ~of::IoActive);
    for (state::IoRecord* io : targets_) {
        switch_on(*io);
        if (io->input && io->owner)
            modify(*io->owner, bf::Active, 0);
    }
    // Active children pushed from the last to the first, so children[0] is on
    // top; RESERVED0 is not tested here.
    graph.stack.clear();
    for (std::size_t k = graph.children.size(); k-- > 0;) {
        state::BehaviorRecord* sub = graph.children[k];
        if ((sub->flags() & bf::Active) == 0 || sub == &graph)
            continue;
        modify(*sub, bf::Reserved0, 0);
        graph.stack.push_back(sub->id);
    }
}

// CKBehavior::FindNextBehaviorsToExecute (2.3).
void GraphInterpreter::find_next_behaviors(state::BehaviorRecord& graph, const state::BehaviorRecord& beh) {
    for (state::IoRecord* out : beh.outputs) {
        if ((out->flags() & of::IoActive) == 0)
            continue;
        state::write(out->port->word, out->flags() & ~of::IoActive);
        for (state::LinkRecord* link : out->links) {
            link->triggered |= lf::TriggeredThisFrame;
            if (link->initial_delay != 0) {
                interp_.queue_link(graph, *link);
                continue;
            }
            if (!link->end)
                continue;
            switch_on(*link->end);
            state::BehaviorRecord* next = link->end->owner;
            if (!link->end->input || !next || next == &graph)
                continue;
            const bool queued = (next->flags() & bf::Reserved0) != 0;
            modify(*next, bf::Active | bf::Reserved0, 0);
            if (!queued)  // else it keeps its place
                interp_.insert_queued(graph, next->id, next->priority);
        }
    }
}

// CKBehavior::CheckBehaviorActivity (2.5).
void GraphInterpreter::check_behavior_activity(state::BehaviorRecord& graph) {
    interp_.walk_delayed(graph);
    if (!graph.delayed.empty()) {
        modify(graph, bf::Active, 0);
        return;
    }
    modify(graph, 0, bf::Active);  // before the children: a graph can be its own
    for (const state::BehaviorRecord* sub : graph.children) {
        if ((sub->flags() & (bf::Active | bf::WaitsForMessage)) != 0) {
            modify(graph, bf::Active, 0);
            return;
        }
    }
    // A script would now clear CK_SCENEOBJECT_ACTIVE in the current scene's
    // descriptor: world state, not here.
}

}  // namespace reck2::reference
