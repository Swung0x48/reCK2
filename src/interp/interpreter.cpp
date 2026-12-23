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

}  // namespace

// --- state access by handle: one place for the rule on entries without state
// Every live entry has state, in a walk or not (spec section 8.1). Only a
// stale handle, or an entry the store was not synced with, has none: its
// state bits read as clear and writes to them are dropped.

std::uint32_t Interpreter::state_flags(BehaviorId b) const {
    const state::BehaviorState* s = store_.behavior(b);
    return s ? s->flags : 0;
}

bool Interpreter::io_active(IoId io) const {
    const std::uint32_t* s = store_.io(io);
    return s && (*s & of::IoActive) != 0;
}

// CKBehaviorIO::Activate.
void Interpreter::set_io_active(IoId io, bool active) {
    if (const std::uint32_t* s = std::as_const(store_).io(io))
        store_.set_io(io, active ? (*s | of::IoActive) : (*s & ~of::IoActive));
}

bool Interpreter::is_active(BehaviorId b) const {
    return (state_flags(b) & bf::Active) != 0;
}

// --- frame ------------------------------------------------------------------

// CKBehaviorManager::PreProcess (CKBehaviorManager.cpp).
void Interpreter::begin_frame() {
    for (BehaviorId b : executed_)
        store_.modify_flags(b, 0, bf::ExecutedLastFrame);
    executed_.clear();
}

// CKBehavior::Execute (CKBehavior.cpp; ck-scheduling.md 2.1).
std::int32_t Interpreter::execute(BehaviorId b) {
    state::BehaviorRecord* s = store_.behavior(b);
    return s ? execute(*s) : block_result::Ok;
}

bool Interpreter::enter(state::BehaviorRecord& b) {
    if (!b.id || depth_ >= MaxExecuteDepth)
        return false;
    ++depth_;
    if ((b.flags & bf::ExecutedLastFrame) == 0) {
        modify(b, bf::ExecutedLastFrame, 0);
        executed_.push_back(b.id);
    }
    return true;
}

std::int32_t Interpreter::execute(state::BehaviorRecord& b) {
    if (!enter(b))
        return block_result::Ok;
    // A function block without USEFUNCTION: CK runs the graph path on a NULL
    // m_GraphData; here it does nothing.
    std::int32_t ret = block_result::Ok;
    if (b.runs == state::Runs::Block) {
        store_.touch(&b, &b);  // no graph executor knows of this call
        ret = run_function(b, *function_of(b));
    } else if (b.runs == state::Runs::Graph)
        ret = graphs_ ? graphs_->execute_graph(b) : block_result::GenericError;
    leave();
    return ret;
}

std::int32_t Interpreter::execute_block(state::BehaviorRecord& b, const KernelFn& function) {
    if (!enter(b))
        return block_result::Ok;
    const std::int32_t ret = run_function(b, function);
    leave();
    return ret;
}

// m_BlockData->m_Function in CK.
const KernelFn* Interpreter::function_of(const state::BehaviorRecord& b) {
    const std::uint32_t import = b.function.prototype.index;
    if (b.function.host != 0 || import >= m_.entry_count())
        return kernels_.slot(m_, b.function);
    if (import >= prototype_functions_.size())
        prototype_functions_.resize(m_.entry_count());
    const KernelFn*& function = prototype_functions_[import];
    if (!function)
        function = kernels_.slot(m_, b.function);
    return function;
}

// CKBehavior::ExecuteFunction (2.7): no function gives CKBR_GENERICERROR
// before ACTIVE is touched; otherwise only bit 0 of the result matters. A
// graph has no BehaviorBlockData, so a graph flagged USEFUNCTION has no
// function either.
std::int32_t Interpreter::run_function(state::BehaviorRecord& b, const KernelFn& function) {
    if (!function)
        return block_result::GenericError;
    const BehaviorId id = b.id;
    BlockContext ctx(*this, id);
    const std::int32_t result = function(ctx);
    if ((result & block_result::ActivateNextFrame) == 0 && b.id == id)  // the block may have freed itself
        modify(b, 0, bf::Active);
    return result;
}

// The delayed branch shared by CheckIOsActivation and
// FindNextBehaviorsToExecute (2.6): a link in flight keeps its countdown and
// is not listed twice.
void Interpreter::queue_link(state::BehaviorState& graph, state::LinkRecord& link) {
    if (link.countdown == 0)
        link.countdown = link.initial_delay;
    if ((link.old_flags & lf::InDelayedList) == 0) {
        link.old_flags |= lf::InDelayedList;
        graph.delayed.push_back(link.id);
    }
}

// The stack insertion of FindNextBehaviorsToExecute (2.3): above the first
// entry, from the top, whose priority is <= `p`.
void Interpreter::insert_queued(state::BehaviorState& graph, BehaviorId b, std::int32_t p) {
    std::vector<BehaviorId>& stack = graph.stack;
    std::size_t pos = stack.size();
    const auto priority = [this](BehaviorId queued) {
        const state::BehaviorRecord* s = store_.behavior(queued);
        return s ? s->priority : 0;
    };
    while (pos > 0 && p < priority(stack[pos - 1]))
        --pos;
    stack.insert(stack.begin() + static_cast<std::ptrdiff_t>(pos), b);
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
        // The list may hold another graph's link: one moved while it counts down.
        store_.touch(link->end, nullptr);
        // No IN / OUT test here, and the owner goes active before the IO.
        if (link->end->owner)
            modify(*link->end->owner, bf::Active, 0);
        switch_on(*link->end);
    }
    delayed.resize(remaining);
}

// --- activation -------------------------------------------------------------

// CKBehavior::Activate (ck-scheduling.md 1.4): the reset test is on the whole
// m_Flags word.
void Interpreter::activate(BehaviorId b, bool active, bool reset) {
    const program::Behavior* beh = m_.behavior(b);
    if (!beh)
        return;
    store_.look(store_.behavior(b));
    const std::uint32_t word = (beh->flags & bf::ProgramMask) | state_flags(b);
    if (reset || word == 0)
        this->reset(b);
    if (active)
        store_.modify_flags(b, bf::Active, 0);
    else
        store_.modify_flags(b, 0, bf::Active);
}

// One bit per module entry per call guards against a cycle of children. Its
// cost grows with the module, not the script; no script does this every frame, so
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
            if (const state::LinkRecord* s = store_.link(l)) {
                store_.look(s);
                state::LinkState loaded = *s;
                loaded.countdown = m_.link(l)->initial_delay;
                store_.set_link(l, loaded);
            }
        if (const state::BehaviorRecord* s = store_.behavior(b)) {
            store_.look(s);
            for (LinkId l : s->delayed)
                store_.clear_in_delayed_list(l);
            store_.set_lists(b, {}, s->stack);
        }
        for (BehaviorId sub : beh->children) {
            if (!m_.behavior(sub))
                continue;
            store_.modify_flags(sub, 0, bf::Active);
            reset_once(sub, reached);
        }
    }
    for (IoId io : beh->inputs)
        set_io_active(io, false);
    for (IoId io : beh->outputs)
        set_io_active(io, false);
    store_.modify_flags(b, bf::LaunchedOnce,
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
        store_.modify_flags(script, bf::ActivateNextFrame | (reset ? bf::ResetNextFrame : 0),
                            bf::DeactivateNextFrame);
    else
        store_.modify_flags(script, bf::DeactivateNextFrame, bf::ActivateNextFrame | bf::ResetNextFrame);
}

// CKBehaviorManager::Execute, the activation pass, for one script.
bool Interpreter::apply_next_frame(BehaviorId script) {
    const std::uint32_t flags = state_flags(script);
    if ((flags & (bf::ActivateNextFrame | bf::DeactivateNextFrame)) == 0)
        return false;
    activate(script, (flags & bf::ActivateNextFrame) != 0, (flags & bf::ResetNextFrame) != 0);
    store_.modify_flags(script, 0, bf::ActivateNextFrame | bf::DeactivateNextFrame | bf::ResetNextFrame);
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
    store_.modify_flags(b, 0, bf::ExecutedLastFrame);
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
