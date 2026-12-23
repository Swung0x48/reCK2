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

std::uint32_t Executor::delay_number(const Instance& in, const Body& body, program::LinkId id) {
    for (std::uint32_t n = 0; n < body.delays.size(); ++n)
        if (in.records.links[body.delays[n].link]->id == id)
            return n;
    return None;
}

// Reads where a graph stands from the store, passing over child `but`. False
// when no body starts from there: something is left on the stack or on a
// child's output, the delayed list holds a link no arc of the body fires, or a
// link with a delay of 1 has another countdown than 0 or 1.
bool Executor::look(const Instance& in, const LinkedBody& linked, Rest& rest, std::uint32_t but) {
    const Source& source = in.compiled->source;
    const Body& body = *linked.body;
    const Records& at = in.records;
    const auto on = [&at](std::uint32_t io) { return (at.ios[io]->bits & of::IoActive) != 0; };

    rest.active = rest.waiting = 0;
    for (std::size_t k = 0; k < body.children.size(); ++k) {
        if (k == but)
            continue;
        const std::uint32_t flags = linked.children[k].record->flags;
        const std::vector<std::uint32_t>& outputs = source.behaviors[body.children[k].behavior].outputs;
        if ((flags & bf::Reserved0) != 0 || std::any_of(outputs.begin(), outputs.end(), on))
            return false;
        rest.active |= std::uint64_t{(flags & bf::Active) != 0} << k;
        rest.waiting |= std::uint64_t{(flags & bf::WaitsForMessage) != 0} << k;
    }
    rest.input = std::any_of(body.inputs.begin(), body.inputs.end(), on);
    const state::BehaviorRecord& graph = *at.behaviors[in.compiled->code.procedures[linked.procedure].graph];
    const std::vector<program::LinkId>& listed = graph.delayed;
    const auto known = [&](program::LinkId l) { return delay_number(in, body, l) != None; };
    const auto usual = [&](const Body::Delay& d) {
        const state::LinkRecord& l = *at.links[d.link];
        const bool in_list = std::find(listed.begin(), listed.end(), l.id) != listed.end();
        return source.links[d.link].delay != 1 ||
               (l.countdown >= 0 && l.countdown <= 1 && in_list == ((l.old_flags & lf::InDelayedList) != 0));
    };
    return graph.stack.empty() && std::all_of(listed.begin(), listed.end(), known) &&
           std::all_of(body.delays.begin(), body.delays.end(), usual);
}

// Of the check mode.
void Executor::check_rest(const Instance& in, const LinkedBody& linked, const Rest& rest, std::uint32_t but) {
    const std::uint64_t compared = but == None ? ~std::uint64_t{0} : ~(std::uint64_t{1} << but);
    Rest now;
    if (!look(in, linked, now, but) || ((now.active ^ rest.active) & compared) != 0 ||
        ((now.waiting ^ rest.waiting) & compared) != 0 || now.input != rest.input)
        ++wrong_rests_;
}

// Whether a graph can start its body; its marks of the last Execute are then
// off, as CheckIOsActivation leaves them.
bool Executor::ready(const Instance& in, LinkedBody& linked) {
    Rest& rest = linked.rest;
    if (rest.start == Rest::Start::Look) {
        ++generic_.looks;
        store_rest(in, linked);
    } else if (check_ && rest.start == Rest::Start::Body) {
        check_rest(in, linked, rest, None);
    }
    if (rest.start == Rest::Start::Generic) {
        ++generic_.not_ready;
        return false;
    }
    if (rest.marks == Rest::Marks::Any) {
        const std::uint32_t graph = in.compiled->code.procedures[linked.procedure].graph;
        for (const std::uint32_t l : in.compiled->source.behaviors[graph].links)
            in.records.links[l]->old_flags &= ~lf::TriggeredThisFrame;
    } else if (rest.marks == Rest::Marks::Written) {
        mark(in, linked, false);
    }
    for (const std::uint32_t n : linked.walked)
        in.records.links[linked.body->delays[n].link]->old_flags &= ~lf::TriggeredThisFrame;
    linked.walked.clear();
    std::fill(linked.fired.begin(), linked.fired.end(), 0);
    rest.marks = Rest::Marks::Owed;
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

// Where a graph stands, from the store. The marks are not part of it: a graph
// may still owe those of its last body.
void Executor::store_rest(const Instance& in, LinkedBody& linked) {
    linked.rest.start = look(in, linked, linked.rest) ? Rest::Start::Body : Rest::Start::Generic;
}

// The generic code of an outermost Execute has run this graph to its end. Its
// child graphs too: it may have switched an input on after the child's own end.
void Executor::generic_ends(Instance& in, LinkedBody& linked) {
    if (in.shared || !linked.body)
        return;
    const auto store = [&](LinkedBody& b) {
        if (!b.code.empty())
            store_rest(in, b);
    };
    store(linked);
    for (const std::uint32_t g : linked.body->graphs)
        store(in.bodies[g]);
}

void Executor::settle(const Instance& in, LinkedBody& linked) {
    if (linked.rest.marks != Rest::Marks::Owed)
        return;
    mark(in, linked, true);
    linked.rest.marks = Rest::Marks::Written;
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
    f.linked->rest.marks = Rest::Marks::Any;
    ++generic_.written_out;
}

void Executor::forget(Instance& in) {
    write_out(in);
    for (LinkedBody& b : in.bodies) {
        if (b.rest.start == Rest::Start::Body)
            b.rest.start = Rest::Start::Look;
        b.rest.marks = Rest::Marks::Any;
    }
}

}  // namespace reck2::lean
