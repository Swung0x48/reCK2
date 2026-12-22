#include "reck2/interp/interpreter.hpp"

#include <cstddef>
#include <utility>

#include "reck2/program/flags.hpp"

namespace reck2::interp {

using program::BehaviorId;
using program::BehaviorKind;
using program::IoId;
using program::LinkId;
using program::ParamId;
using program::ParamInId;
namespace bf = program::behavior_flags;
namespace of = program::object_flags;
namespace lf = state::link_old_flags;

namespace {

// Nested Execute calls deeper than this do nothing. CK has no limit and
// overflows the stack on a cycle of children that never ends; real graphs
// nest a few dozen levels at most.
constexpr std::size_t MaxExecuteDepth = 1024;

// CKBehavior::ModifyFlags, on the state bits.
void modify(state::BehaviorState& s, std::uint32_t add, std::uint32_t remove) {
    s.flags = ((s.flags | add) & ~remove) & bf::StateMask;
}

// CKBehaviorIO::Activate.
void switch_on(state::IoRecord& io) {
    io.bits |= of::IoActive;
}

std::int32_t priority(const program::Module& m, BehaviorId b) {
    const program::Behavior* beh = m.behavior(b);
    return beh ? beh->priority : 0;
}

// The delayed branch shared by CheckIOsActivation and
// FindNextBehaviorsToExecute (2.6): a link in flight keeps its countdown and
// is not listed twice.
void queue_link(state::BehaviorState& graph, state::LinkRecord& link) {
    if (link.countdown == 0)
        link.countdown = link.initial_delay;
    if ((link.old_flags & lf::InDelayedList) == 0) {
        link.old_flags |= lf::InDelayedList;
        graph.delayed.push_back(link.id);
    }
}

}  // namespace

// --- state access by handle: one place for the rule on entries without state
// Every live entry has state, in a walk or not (spec section 8.1). Only a
// stale handle, or an entry the store was not synced with, has none: its
// state bits read as clear and writes to them are dropped.

std::uint32_t Interpreter::state_flags(BehaviorId b) const {
    const state::BehaviorState* s = store_.behavior(b);
    return s ? s->flags : 0;
}

void Interpreter::modify_flags(BehaviorId b, std::uint32_t add, std::uint32_t remove) {
    if (state::BehaviorState* s = store_.behavior(b))
        modify(*s, add, remove);
}

bool Interpreter::io_active(IoId io) const {
    const std::uint32_t* s = store_.io(io);
    return s && (*s & of::IoActive) != 0;
}

// CKBehaviorIO::Activate.
void Interpreter::set_io_active(IoId io, bool active) {
    if (std::uint32_t* s = store_.io(io))
        *s = active ? (*s | of::IoActive) : (*s & ~of::IoActive);
}

bool Interpreter::is_active(BehaviorId b) const {
    return (state_flags(b) & bf::Active) != 0;
}

// --- frame ------------------------------------------------------------------

// CKBehaviorManager::PreProcess (CKBehaviorManager.cpp).
void Interpreter::begin_frame() {
    for (BehaviorId b : executed_)
        modify_flags(b, 0, bf::ExecutedLastFrame);
    executed_.clear();
}

// CKBehavior::Execute (CKBehavior.cpp; ck-scheduling.md 2.1).
std::int32_t Interpreter::execute(BehaviorId b) {
    state::BehaviorRecord* s = store_.behavior(b);
    return s ? execute(*s) : block_result::Ok;
}

std::int32_t Interpreter::execute(state::BehaviorRecord& b) {
    if (!b.entry || depth_ >= MaxExecuteDepth)
        return block_result::Ok;
    ++depth_;

    if ((b.flags & bf::ExecutedLastFrame) == 0) {
        modify(b, bf::ExecutedLastFrame, 0);
        executed_.push_back(b.id);
    }

    std::int32_t ret = block_result::Ok;
    if ((b.entry->flags & bf::UseFunction) != 0)
        ret = execute_function(b);
    else if (b.entry->kind == BehaviorKind::Graph)
        ret = execute_graph(b);
    // A function block without USEFUNCTION: CK runs the graph path on a NULL
    // m_GraphData; here it does nothing.

    --depth_;
    return ret;
}

// The graph part of CKBehavior::Execute (2.1): tier 1 first, when there is
// one; tier 0 does what it leaves.
std::int32_t Interpreter::execute_graph(state::BehaviorRecord& graph) {
    const GraphRun run = tier1_ ? tier1_->run_graph(graph.id) : GraphRun{};
    if (run.outcome == GraphRun::Outcome::Done)
        return run.result;
    if (run.outcome == GraphRun::Outcome::NotRun)
        check_ios_activation(graph);
    return finish_graph(graph, run.pops, run.last);
}

// The loop and the end of CKBehavior::Execute (2.1, 2.4), from a point
// reached after `pops` pops: FindNextBehaviorsToExecute for `last` first,
// when a sub-behaviour ran since the last pop (a hand-back from tier 1).
std::int32_t Interpreter::finish_graph(state::BehaviorRecord& graph, std::int32_t pops, BehaviorId last) {
    if (const state::BehaviorRecord* ran = store_.behavior(last))
        find_next_behaviors(graph, *ran);
    std::int32_t ret = block_result::Ok;
    // The stack lives in the store: a loop-limit break leaves the rest of
    // it there (2.4), and a nested Execute may touch it.
    while (!graph.stack.empty()) {
        if (pops > max_iterations_) {
            ret = block_result::InfiniteLoop;  // WarnInfiniteLoop prints a console line
            break;
        }
        ++pops;
        const BehaviorId sub = graph.stack.back();
        graph.stack.pop_back();
        state::BehaviorRecord* s = store_.behavior(sub);
        if (!s)
            continue;
        modify(*s, 0, bf::Reserved0);
        execute(*s);  // return value ignored; runs whatever its ACTIVE is now
        if (s->id == sub)  // the block may have freed itself
            find_next_behaviors(graph, *s);
    }
    check_behavior_activity(graph);
    return ret;
}

// The function a block runs: m_BlockData->m_Function in CK.
const KernelFn* Interpreter::kernel_of(const program::Behavior& beh) {
    if (beh.kind != BehaviorKind::Function)
        return nullptr;
    const std::uint32_t import = beh.function.prototype.index;
    if (beh.function.host != 0 || import >= m_.entry_count())
        return kernels_.find(m_, beh.function);
    if (import >= prototype_kernels_.size())
        prototype_kernels_.resize(m_.entry_count());
    const KernelFn*& fn = prototype_kernels_[import];
    if (!fn)
        fn = kernels_.find(m_, beh.function);
    return fn && *fn ? fn : nullptr;  // an empty function counts as none
}

// CKBehavior::ExecuteFunction (2.7): no function gives CKBR_GENERICERROR
// before ACTIVE is touched; otherwise only bit 0 of the result matters. A
// graph has no BehaviorBlockData, so a graph flagged USEFUNCTION has no
// function either.
std::int32_t Interpreter::execute_function(state::BehaviorRecord& b) {
    const KernelFn* fn = kernel_of(*b.entry);
    if (!fn)
        return block_result::GenericError;
    const BehaviorId id = b.id;
    BlockContext ctx(*this, id);
    const std::int32_t result = (*fn)(ctx);
    if ((result & block_result::ActivateNextFrame) == 0 && b.id == id)
        modify(b, 0, bf::Active);
    return result;
}

// CKBehavior::CheckIOsActivation (2.2).
void Interpreter::check_ios_activation(state::BehaviorRecord& graph) {
    sources_.clear();
    targets_.clear();
    for (state::LinkRecord* link : graph.links) {
        link->old_flags &= ~lf::TriggeredThisFrame;
        if (!link->start || (link->start->bits & of::IoActive) == 0)
            continue;
        sources_.push_back(link->start);
        link->old_flags |= lf::TriggeredThisFrame;
        if (link->initial_delay != 0)
            queue_link(graph, *link);
        else if (link->end)
            targets_.push_back(link->end);
    }
    // All sources first, then all targets.
    for (state::IoRecord* io : sources_)
        io->bits &= ~of::IoActive;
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
        if ((sub->flags & bf::Active) == 0 || sub == &graph)
            continue;
        modify(*sub, bf::Reserved0, 0);
        graph.stack.push_back(sub->id);
    }
}

// CKBehavior::FindNextBehaviorsToExecute (2.3).
void Interpreter::find_next_behaviors(state::BehaviorRecord& graph, const state::BehaviorRecord& beh) {
    for (state::IoRecord* out : beh.outputs) {
        if ((out->bits & of::IoActive) == 0)
            continue;
        out->bits &= ~of::IoActive;
        for (state::LinkRecord* link : out->links) {
            link->old_flags |= lf::TriggeredThisFrame;
            if (link->initial_delay != 0) {
                queue_link(graph, *link);
                continue;
            }
            if (!link->end)
                continue;
            switch_on(*link->end);
            state::BehaviorRecord* next = link->end->owner;
            if (!link->end->input || !next || next == &graph)
                continue;
            const bool queued = (next->flags & bf::Reserved0) != 0;
            modify(*next, bf::Active | bf::Reserved0, 0);
            if (!queued)  // else it keeps its place
                insert_queued(graph, next->id, next->entry->priority);
        }
    }
}

// The stack insertion of FindNextBehaviorsToExecute (2.3): above the first
// entry, from the top, whose priority is <= `p`.
void Interpreter::insert_queued(state::BehaviorState& graph, BehaviorId b, std::int32_t p) {
    std::vector<BehaviorId>& stack = graph.stack;
    std::size_t pos = stack.size();
    while (pos > 0 && p < priority(m_, stack[pos - 1]))
        --pos;
    stack.insert(stack.begin() + static_cast<std::ptrdiff_t>(pos), b);
}

// CKBehavior::CheckBehaviorActivity (2.5).
void Interpreter::check_behavior_activity(state::BehaviorRecord& graph) {
    walk_delayed(graph);
    if (!graph.delayed.empty()) {
        modify(graph, bf::Active, 0);
        return;
    }
    modify(graph, 0, bf::Active);  // before the children: a graph can be its own
    for (const state::BehaviorRecord* sub : graph.children) {
        if ((sub->flags & (bf::Active | bf::WaitsForMessage)) != 0) {
            modify(graph, bf::Active, 0);
            return;
        }
    }
    // A script would now clear CK_SCENEOBJECT_ACTIVE in the current scene's
    // descriptor: world state, not here.
}

// The delayed-list walk of CheckBehaviorActivity (2.5, 2.6): the links still
// counting down stay, in order. Nothing in the walk adds to the list.
void Interpreter::walk_delayed(state::BehaviorState& graph) {
    std::vector<LinkId>& delayed = graph.delayed;
    std::size_t remaining = 0;
    for (std::size_t i = 0; i < delayed.size(); ++i) {
        const LinkId l = delayed[i];
        state::LinkRecord* link = store_.link(l);
        if (!link)
            continue;
        link->old_flags |= lf::TriggeredThisFrame;
        link->countdown = static_cast<std::int16_t>(link->countdown - 1);  // SetActivationDelay stores a short
        if (link->countdown > 0) {
            delayed[remaining++] = l;
            continue;
        }
        link->countdown = 0;
        link->old_flags &= ~lf::InDelayedList;
        if (!link->end)
            continue;
        // No IN / OUT test here, and the owner goes active before the IO.
        if (link->end->owner)
            modify(*link->end->owner, bf::Active, 0);
        switch_on(*link->end);
    }
    delayed.resize(remaining);
}

void SchedulerSteps::queue_link(BehaviorId graph, LinkId l) {
    if (state::LinkRecord* link = interp_.store_.link(l))
        interp::queue_link(*interp_.store_.behavior(graph), *link);
}

// --- activation -------------------------------------------------------------

// CKBehavior::Activate (ck-scheduling.md 1.4): the reset test is on the whole
// m_Flags word.
void Interpreter::activate(BehaviorId b, bool active, bool reset) {
    const program::Behavior* beh = m_.behavior(b);
    if (!beh)
        return;
    const std::uint32_t word = (beh->flags & bf::ProgramMask) | state_flags(b);
    if (reset || word == 0)
        this->reset(b);
    if (active)
        modify_flags(b, bf::Active, 0);
    else
        modify_flags(b, 0, bf::Active);
}

// One bit per module entry per call guards against a cycle of children. Its
// cost grows with the module, not the script; tier 0 is not the fast path, so
// it stays (no behaviour depends on it beyond the cycle case).
void Interpreter::reset(BehaviorId b) {
    std::vector<bool> reached(m_.entry_count(), false);
    reset_once(b, reached);
}

// CKBehavior::Reset (CKBehavior.cpp; ck-scheduling.md 1.4). It leaves the
// behaviour's own ACTIVE, RESERVED0 and iterator stack alone.
void Interpreter::reset_once(BehaviorId b, std::vector<bool>& reached) {
    const program::Behavior* beh = m_.behavior(b);
    if (!beh || reached[b.index])
        return;
    reached[b.index] = true;
    if (beh->kind == BehaviorKind::Graph) {
        for (LinkId l : beh->links)
            if (const program::Link* link = m_.link(l))
                if (state::LinkState* ls = store_.link(l))
                    ls->countdown = link->initial_delay;
        if (state::BehaviorState* s = store_.behavior(b)) {
            for (LinkId l : s->delayed)
                if (state::LinkState* ls = store_.link(l))
                    ls->old_flags &= ~lf::InDelayedList;
            s->delayed.clear();
        }
        for (BehaviorId sub : beh->children) {
            if (!m_.behavior(sub))
                continue;
            modify_flags(sub, 0, bf::Active);
            reset_once(sub, reached);
        }
    }
    for (IoId io : beh->inputs)
        set_io_active(io, false);
    for (IoId io : beh->outputs)
        set_io_active(io, false);
    modify_flags(b, bf::LaunchedOnce,
                 bf::WaitsForMessage | bf::ResetNextFrame | bf::DeactivateNextFrame | bf::ActivateNextFrame);
    if ((beh->flags & bf::Script) != 0 && !beh->inputs.empty())
        set_io_active(beh->inputs[0], true);  // ActivateInput(0, TRUE)
}

// CKScene::ActivateScript, the flags only (CKScene.cpp): it returns for a
// behaviour that is not a script (GetType).
void Interpreter::request_activation(BehaviorId script, bool activate, bool reset) {
    const program::Behavior* beh = m_.behavior(script);
    if (!beh || (beh->flags & bf::Script) == 0)
        return;
    if (activate)
        modify_flags(script, bf::ActivateNextFrame | (reset ? bf::ResetNextFrame : 0), bf::DeactivateNextFrame);
    else
        modify_flags(script, bf::DeactivateNextFrame, bf::ActivateNextFrame | bf::ResetNextFrame);
}

// CKBehaviorManager::Execute, the activation pass, for one script.
bool Interpreter::apply_next_frame(BehaviorId script) {
    const std::uint32_t flags = state_flags(script);
    if ((flags & (bf::ActivateNextFrame | bf::DeactivateNextFrame)) == 0)
        return false;
    activate(script, (flags & bf::ActivateNextFrame) != 0, (flags & bf::ResetNextFrame) != 0);
    modify_flags(script, 0, bf::ActivateNextFrame | bf::DeactivateNextFrame | bf::ResetNextFrame);
    return true;
}

// Once per behaviour per call, as reset (CK recurses into a cycle of children).
void Interpreter::reset_execution_time(BehaviorId b) {
    std::vector<bool> reached(m_.entry_count(), false);
    reset_execution_time_once(b, reached);
}

// CKBehavior::ResetExecutionTime (CKBehavior.cpp): the flag and every
// sub-behaviour's, directly; CKBehaviorManager::m_Behaviors keeps them.
void Interpreter::reset_execution_time_once(BehaviorId b, std::vector<bool>& reached) {
    const program::Behavior* beh = m_.behavior(b);
    if (!beh || reached[b.index])
        return;
    reached[b.index] = true;
    modify_flags(b, 0, bf::ExecutedLastFrame);
    for (BehaviorId sub : beh->children)
        reset_execution_time_once(sub, reached);
}

// --- BlockContext: the CKBehavior calls of CKBehavior.cpp -------------------

namespace {

template <typename T>
T at(const std::vector<T>& list, std::int32_t pos) {
    if (pos < 0 || static_cast<std::size_t>(pos) >= list.size())
        return T{};
    return list[static_cast<std::size_t>(pos)];
}

const program::Behavior NoBehavior{};

}  // namespace

const program::Behavior& BlockContext::self() const {
    const program::Behavior* b = interp_.m_.behavior(block_);
    return b ? *b : NoBehavior;
}

IoId BlockContext::input(std::int32_t pos) const {
    return at(self().inputs, pos);
}

IoId BlockContext::output(std::int32_t pos) const {
    return at(self().outputs, pos);
}

ParamInId BlockContext::input_param(std::int32_t pos) const {
    return at(self().input_params, pos);
}

ParamId BlockContext::output_param(std::int32_t pos) const {
    return at(self().output_params, pos);
}

ParamId BlockContext::local_param(std::int32_t pos) const {
    return at(self().local_params, pos);
}

std::int32_t BlockContext::input_count() const {
    return static_cast<std::int32_t>(self().inputs.size());
}

std::int32_t BlockContext::output_count() const {
    return static_cast<std::int32_t>(self().outputs.size());
}

bool BlockContext::is_input_active(std::int32_t pos) const {
    return interp_.io_active(input(pos));
}

void BlockContext::activate_input(std::int32_t pos, bool active) {
    interp_.set_io_active(input(pos), active);
}

bool BlockContext::is_output_active(std::int32_t pos) const {
    return interp_.io_active(output(pos));
}

void BlockContext::activate_output(std::int32_t pos, bool active) {
    interp_.set_io_active(output(pos), active);
}

std::span<const std::uint8_t> BlockContext::read_input(std::int32_t pos) {
    return interp_.values().read(input_param(pos));
}

value::Result BlockContext::get_input_value(std::int32_t pos, std::span<std::uint8_t> buf) {
    const ParamInId in = input_param(pos);
    if (!interp_.m_.param_in(in))
        return value::Result::InvalidParameter;
    return interp_.values().get_value(in, buf);
}

bool BlockContext::is_input_param_enabled(std::int32_t pos) const {
    const ParamInId in = input_param(pos);
    if (!interp_.m_.param_in(in))
        return false;
    const std::uint32_t* s = interp_.store_.param_in(in);
    return !s || (*s & of::ParamDisabled) == 0;
}

// CKParameterIn::Enable.
void BlockContext::enable_input_param(std::int32_t pos, bool enable) {
    if (std::uint32_t* s = interp_.store_.param_in(input_param(pos)))
        *s = enable ? (*s & ~of::ParamDisabled) : (*s | of::ParamDisabled);
}

value::Result BlockContext::get_output_value(std::int32_t pos, std::span<std::uint8_t> buf) {
    return interp_.values().get_value(output_param(pos), buf);
}

value::Result BlockContext::set_output_value(std::int32_t pos, const std::uint8_t* buf, std::int32_t size) {
    return interp_.values().set_value(output_param(pos), buf, size);
}

std::span<std::uint8_t> BlockContext::output_write_ptr(std::int32_t pos) {
    return interp_.values().write_ptr(output_param(pos));
}

bool BlockContext::is_output_param_enabled(std::int32_t pos) const {
    const ParamId p = output_param(pos);
    if (!interp_.m_.param(p))
        return false;
    const state::ParamState* s = interp_.store_.param(p);
    return !s || (s->object_flags & of::ParamDisabled) == 0;
}

// CKParameter::Enable.
void BlockContext::enable_output_param(std::int32_t pos, bool enable) {
    if (std::uint32_t* s = interp_.store_.param_flags(output_param(pos)))
        *s = enable ? (*s & ~of::ParamDisabled) : (*s | of::ParamDisabled);
}

value::Result BlockContext::get_local_value(std::int32_t pos, std::span<std::uint8_t> buf) {
    return interp_.values().get_value(local_param(pos), buf);
}

value::Result BlockContext::set_local_value(std::int32_t pos, const std::uint8_t* buf, std::int32_t size) {
    return interp_.values().set_value(local_param(pos), buf, size);
}

std::span<std::uint8_t> BlockContext::local_write_ptr(std::int32_t pos) {
    return interp_.values().write_ptr(local_param(pos));
}

std::span<const std::uint8_t> BlockContext::local_read(std::int32_t pos) {
    return interp_.values().read(local_param(pos));
}

}  // namespace reck2::interp
