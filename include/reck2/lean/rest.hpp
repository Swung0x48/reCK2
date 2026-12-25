#pragma once

// Where a graph stands between two Executes, and what a body owes the host's
// state (docs/spec/lean-code.md section 8): a part of the executor, included by
// executor.hpp.

#include <algorithm>
#include <bit>
#include <cstddef>
#include <cstdint>

#include "reck2/lean/executor.hpp"
#include "reck2/program/flags.hpp"

namespace reck2::lean {

template <typename Host>
std::uint32_t Executor<Host>::delay_number(const Instance<Host>& in, const Body& body, const Link* link) {
    for (std::uint32_t n = 0; n < body.delays.size(); ++n)
        if (in.records.links[body.delays[n].link] == link)
            return n;
    return None;
}

template <typename Host>
bool Executor<Host>::input_on(const Instance<Host>& in, const Body& body) const {
    return std::any_of(body.inputs.begin(), body.inputs.end(),
                       [&](std::uint32_t io) { return host_.active(*in.records.ios[io]); });
}

// Reads where a graph stands, passing over child `but`, from the flags of its
// children, whatever the masks say. False when no body
// starts from there: something is left on the stack or on a child's output, the
// delayed list holds a link no arc of the body fires, or, of a host that is told
// of every writer, a link with a delay of 1 has another countdown than 0 or 1.
template <typename Host>
bool Executor<Host>::look(const Instance<Host>& in, const Linked& linked, Rest& rest, own::ChildMasks& masks,
                          std::uint32_t but) {
    namespace bf = program::behavior_flags;
    const Source& source = in.compiled->source;
    const Body& body = *linked.body;
    const Records<Host>& at = in.records;
    const auto on = [&](std::uint32_t io) { return host_.active(*at.ios[io]); };

    masks = {};
    for (std::size_t k = 0; k < body.children.size(); ++k) {
        if (k == but)
            continue;
        const std::uint32_t flags = host_.flags(*linked.children[k].record);
        const std::vector<std::uint32_t>& outputs = source.behaviors[body.children[k].behavior].outputs;
        if ((flags & bf::Reserved0) != 0 || std::any_of(outputs.begin(), outputs.end(), on))
            return false;
        masks.active |= std::uint64_t{(flags & bf::Active) != 0} << k;
        masks.waiting |= std::uint64_t{(flags & bf::WaitsForMessage) != 0} << k;
    }
    rest.input = input_on(in, body);

    Behavior& graph = *at.behaviors[linked.procedure->graph];
    bool known = true;
    host_.each_delayed(graph, [&](const Link* l) { known &= delay_number(in, body, l) != None; });
    if (!known || !host_.empty(graph))
        return false;
    if constexpr (!OwnsState<Host>)  // else the tail goes by what the countdown says
        for (const Body::Delay& d : body.delays) {
            if (source.links[d.link].delay != 1)
                continue;
            Link& l = *at.links[d.link];
            const std::int32_t countdown = host_.countdown(l);
            bool listed = false;
            host_.each_delayed(graph, [&](const Link* x) { listed |= x == &l; });
            if (countdown < 0 || countdown > 1 ||
                listed != ((host_.marks(l) & program::link_old_flags::InDelayedList) != 0))
                return false;
        }
    return true;
}

// Of the check mode.
template <typename Host>
void Executor<Host>::check_rest(const Instance<Host>& in, const Linked& linked, const Rest& rest,
                                const own::ChildMasks& masks, std::uint32_t but) {
    const std::uint64_t compared = but == None ? ~std::uint64_t{0} : ~(std::uint64_t{1} << but);
    Rest now;
    own::ChildMasks seen;
    if (!look(in, linked, now, seen, but) || ((seen.active ^ masks.active) & compared) != 0 ||
        ((seen.waiting ^ masks.waiting) & compared) != 0 || (!OwnsState<Host> && now.input != rest.input))
        ++wrong_rests_;
}

// Whether a graph can start its body; its marks of the last Execute are then
// off, as CheckIOsActivation leaves them.
template <typename Host>
bool Executor<Host>::ready(const Instance<Host>& in, Linked& linked, const Behavior& behavior) {
    Rest& rest = linked.rest;
    if (rest.start == Rest::Start::Look) {
        ++generic_.looks;
        store_rest(in, linked);
    } else if (check_ && rest.start == Rest::Start::Body) {
        check_rest(in, linked, rest, masks(linked, behavior), None);
    }
    if (rest.start == Rest::Start::Generic) {
        ++generic_.not_ready;
        return false;
    }
    if constexpr (OwnsState<Host>) {
        rest.input = host_.any_input(behavior);
    } else {
        const std::uint32_t triggered = program::link_old_flags::TriggeredThisFrame;
        if (rest.marks == Rest::Marks::Any) {
            const std::uint32_t graph = linked.procedure->graph;
            for (const std::uint32_t l : in.compiled->source.behaviors[graph].links)
                host_.unmark(*in.records.links[l], triggered);
        } else if (rest.marks == Rest::Marks::Written) {
            mark(in, linked, false);
        }
        for (const std::uint32_t n : linked.walked)
            host_.unmark(*in.records.links[linked.body->delays[n].link], triggered);
        std::fill(linked.fired.begin(), linked.fired.end(), 0);
        rest.marks = Rest::Marks::Owed;
    }
    linked.walked.clear();
    return true;
}

// The marks of the arcs that fired, on or off.
template <typename Host>
void Executor<Host>::mark(const Instance<Host>& in, const Linked& linked, bool on) {
    const std::uint32_t triggered = program::link_old_flags::TriggeredThisFrame;
    for (std::size_t w = 0; w < linked.fired.size(); ++w)
        for (std::uint64_t bits = linked.fired[w]; bits != 0; bits &= bits - 1)
            for (const std::uint32_t l : linked.body->arcs[w * 64 + static_cast<std::size_t>(std::countr_zero(bits))]) {
                Link& link = *in.records.links[l];
                if (on)
                    host_.mark(link, triggered);
                else
                    host_.unmark(link, triggered);
            }
}

// Where a graph stands, from the host. The marks are not part of it: a graph
// may still owe those of its last body.
template <typename Host>
void Executor<Host>::store_rest(const Instance<Host>& in, Linked& linked) {
    own::ChildMasks seen;
    linked.rest.start = look(in, linked, linked.rest, seen) ? Rest::Start::Body : Rest::Start::Generic;
    if constexpr (!OwnsState<Host>)
        linked.masks = seen;
}

template <typename Host>
bool Executor<Host>::all_at_rest(Instance<Host>& in) {
    ++generic_.looks;
    bool all = true;
    for (Linked& b : in.bodies) {
        if (b.code.empty())
            return false;
        if (b.rest.start != Rest::Start::Body)  // else a body left it so, and nobody has written since
            store_rest(in, b);
        all = all && b.rest.start == Rest::Start::Body;
    }
    return all;
}

// The generic code of an outermost Execute has run this graph to its end. Its
// child graphs too: it may have switched an input on after the child's own end.
template <typename Host>
void Executor<Host>::generic_ends(Instance<Host>& in, Linked& linked) {
    if (in.shared || !linked.body)
        return;
    const auto store = [&](Linked& b) {
        if (!b.code.empty())
            store_rest(in, b);
    };
    store(linked);
    for (const std::uint32_t g : linked.body->graphs)
        store(in.bodies[g]);
}

template <typename Host>
void Executor<Host>::settle([[maybe_unused]] const Instance<Host>& in, [[maybe_unused]] Linked& linked) {
    if constexpr (KeepsMarks<Host>)
        if (linked.rest.marks == Rest::Marks::Owed) {
            mark(in, linked, true);
            linked.rest.marks = Rest::Marks::Written;
        }
}

template <typename Host>
void Executor<Host>::write_out(Instance<Host>& in) {
    using Since = typename Instance<Host>::Since;
    if (in.since != Since::Ran)
        return;
    in.since = Since::Written;
    for (Linked& b : in.bodies)
        settle(in, b);
    std::size_t late_end = late_.size();
    for (std::size_t i = frames_.size(); i-- > 0;) {
        Frame<Host>& f = frames_[i];
        if (f.instance == &in) {
            in.since = Since::Ran;  // and goes on running
            if (f.native)
                in.native->disturbed();
            if (f.body)
                write_out(f, late_end);
        }
        late_end = f.late;
    }
}

// All a body in progress owes; its fired links with a delay of 1 are
// late_[f.late, late_end).
template <typename Host>
void Executor<Host>::write_out(Frame<Host>& f, std::size_t late_end) {
    const Linked& linked = *f.linked;
    settle(*f.instance, *f.linked);
    const auto push = [&](std::size_t child) {
        Behavior& b = *linked.children[child].record;
        host_.add_flags(b, program::behavior_flags::Reserved0);
        host_.push(*f.graph, b);
    };
    host_.clear_stack(*f.graph);
    for (std::uint64_t first = f.first; first != 0;) {
        const int top = 63 - std::countl_zero(first);
        push(static_cast<std::size_t>(top));
        first &= ~(std::uint64_t{1} << top);
    }
    for (std::size_t i = 0; i < f.depth; ++i)
        push(f.queue[i]);
    for (std::size_t i = f.late; i < late_end; ++i)
        host_.queue_link(*f.graph, *f.instance->records.links[linked.body->delays[late_[i]].link]);
    f.next = f.child ? linked.procedure->subs[f.child_number].after : linked.procedure->loop;
    f.body = false;
    f.linked->rest.marks = Rest::Marks::Any;
    ++generic_.written_out;
}

template <typename Host>
void Executor<Host>::forget(Instance<Host>& in) {
    using Since = typename Instance<Host>::Since;
    if (in.since == Since::Forgotten)
        return;
    write_out(in);
    if (in.since == Since::Written)
        in.since = Since::Forgotten;
    in.at_rest = false;
    for (Linked& b : in.bodies) {
        if (b.rest.start == Rest::Start::Body)
            b.rest.start = Rest::Start::Look;
        b.rest.marks = Rest::Marks::Any;
    }
}

}  // namespace reck2::lean
