// Where a graph stands between two Executes, and what a body owes the store
// (executor.hpp; docs/spec/lean-code.md section 8).

#include <algorithm>
#include <bit>
#include <cstddef>

#include "reck2/lean/executor.hpp"
#include "reck2/program/flags.hpp"

namespace reck2::lean {

namespace bf = program::behavior_flags;
namespace of = program::object_flags;
namespace lf = state::link_old_flags;

// Reads where a graph stands from the store. False when no body starts from
// there: something is left on the stack or on a child's output, a link with a
// delay of 1 has another countdown than 0 or 1 or is on its way already, or
// more than one own input is on.
bool Executor::look(const Instance& in, const LinkedBody& linked, Rest& rest) {
    const Source& source = in.compiled->source;
    const Body& body = *linked.body;
    const Records& at = in.records;
    const auto on = [&at](std::uint32_t io) { return (at.ios[io]->bits & of::IoActive) != 0; };

    rest.active = rest.waiting = rest.inputs = 0;
    for (std::size_t k = 0; k < body.children.size(); ++k) {
        const std::uint32_t flags = linked.children[k].record->flags;
        const std::vector<std::uint32_t>& outputs = source.behaviors[body.children[k].behavior].outputs;
        if ((flags & bf::Reserved0) != 0 || std::any_of(outputs.begin(), outputs.end(), on))
            return false;
        rest.active |= std::uint64_t{(flags & bf::Active) != 0} << k;
        rest.waiting |= std::uint64_t{(flags & bf::WaitsForMessage) != 0} << k;
    }
    for (std::size_t k = 0; k < body.inputs.size(); ++k)
        rest.inputs |= std::uint64_t{on(body.inputs[k])} << k;
    return at.behaviors[in.compiled->code.procedures[linked.procedure].graph]->stack.empty() &&
           std::popcount(rest.inputs) <= 1 &&
           std::none_of(body.delays.begin(), body.delays.end(), [&at](const Body::Delay& d) {
               const state::LinkRecord& l = *at.links[d.link];
               return l.countdown < 0 || l.countdown > 1 || (l.old_flags & lf::InDelayedList) != 0;
           });
}

// Whether a graph can start its body; its marks of the last Execute are then
// off, as CheckIOsActivation leaves them.
bool Executor::ready(const Instance& in, LinkedBody& linked) {
    Rest& rest = linked.rest;
    if (rest.start == Rest::Start::Look) {
        ++generic_.looks;
        if (!look(in, linked, rest)) {
            ++generic_.not_ready;
            return false;
        }
        const std::uint32_t graph = in.compiled->code.procedures[linked.procedure].graph;
        for (const std::uint32_t l : in.compiled->source.behaviors[graph].links)
            in.records.links[l]->old_flags &= ~lf::TriggeredThisFrame;
    } else {
        if (check_) {
            Rest now;
            if (!look(in, linked, now) || now.active != rest.active || now.waiting != rest.waiting ||
                now.inputs != rest.inputs)
                ++wrong_rests_;
        }
        if ((rest.inputs & (rest.inputs - 1)) != 0) {  // more than one
            ++generic_.not_ready;
            return false;
        }
        if (rest.written)
            mark(in, linked, false);
    }
    std::fill(linked.fired.begin(), linked.fired.end(), 0);
    rest.written = false;
    return true;
}

// The marks of the arcs that fired, on or off.
void Executor::mark(const Instance& in, const LinkedBody& linked, bool on) {
    for (std::size_t w = 0; w < linked.fired.size(); ++w)
        for (std::uint64_t bits = linked.fired[w]; bits != 0; bits &= bits - 1)
            for (const std::uint32_t l : linked.body->arcs[w * 64 + static_cast<std::size_t>(std::countr_zero(bits))]) {
                std::uint32_t& flags = in.records.links[l]->old_flags;
                flags = on ? flags | lf::TriggeredThisFrame : flags & ~lf::TriggeredThisFrame;
            }
}

// The generic code runs this graph now: it takes back what marks there are,
// and writes its child graphs' inputs.
void Executor::leave_generic(Instance& in, LinkedBody& linked) {
    const auto unknown = [](LinkedBody& b) {
        if (b.rest.start == Rest::Start::Body)
            b.rest.start = Rest::Start::Look;
    };
    unknown(linked);
    linked.rest.written = true;
    if (linked.body)
        for (const std::uint32_t g : linked.body->graphs)
            unknown(in.bodies[g]);
}

void Executor::settle(const Instance& in, LinkedBody& linked) {
    if (linked.rest.written)
        return;
    mark(in, linked, true);
    linked.rest.written = true;
}

void Executor::write_out(Instance& in) {
    for (LinkedBody& b : in.bodies)
        settle(in, b);
    std::size_t late_end = late_.size();
    for (std::size_t i = frames_.size(); i-- > 0;) {
        Frame& f = frames_[i];
        if (f.instance == &in && f.body)
            write_out(f, late_end);
        late_end = f.late;
    }
}

// All a body in progress owes; its fired links with a delay of 1 are
// late_[f.late, late_end).
void Executor::write_out(Frame& f, std::size_t late_end) {
    const LinkedBody& linked = *f.linked;
    settle(*f.instance, *f.linked);
    const auto push = [&](std::size_t child) {
        state::BehaviorRecord& b = *linked.children[child].record;
        b.flags |= bf::Reserved0;
        f.graph->stack.push_back(b.id);
    };
    f.graph->stack.clear();
    for (std::uint64_t first = f.first; first != 0;) {
        const int top = 63 - std::countl_zero(first);
        push(static_cast<std::size_t>(top));
        first &= ~(std::uint64_t{1} << top);
    }
    for (std::size_t i = 0; i < f.depth; ++i)
        push(f.queue[i]);
    for (std::size_t i = f.late; i < late_end; ++i)
        interp_.queue_link(*f.graph, *f.instance->records.links[linked.body->delays[late_[i]].link]);
    f.next = f.child ? f.procedure->subs[f.child_number].after : f.procedure->loop;
    f.body = false;
    ++generic_.written_out;
    leave_generic(*f.instance, *f.linked);
}

void Executor::forget(Instance& in) {
    write_out(in);
    for (LinkedBody& b : in.bodies)
        if (b.rest.start == Rest::Start::Body)
            b.rest.start = Rest::Start::Look;
}

}  // namespace reck2::lean
