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

// Whether the body of a graph that has one queues this link: an own input starts it, or an output of a child that lists
// it, and it has a delay.
template <typename Host>
bool Executor<Host>::queued_by_body(const Instance<Host>& in, std::uint32_t graph, const Link* link) {
    const Source& source = in.compiled->source;
    for (const std::uint32_t n : source.behaviors[graph].links) {
        if (in.records.links[n] != link)
            continue;
        const Source::Link& l = source.links[n];
        if (l.delay == 0 || l.start == None)
            return false;
        const Source::Io& from = source.ios[l.start];
        return from.owner == graph || std::find(from.links.begin(), from.links.end(), n) != from.links.end();
    }
    return false;
}

// The part of look() that native code can start by, so it goes by the Source alone, of a graph that has a body or could
// have one.
template <typename Host>
bool Executor<Host>::nothing_left(const Instance<Host>& in, std::uint32_t graph, own::ChildMasks& masks,
                                  std::uint32_t but, const WideQueue* wide) const {
    namespace bf = program::behavior_flags;
    const Source& source = in.compiled->source;
    const std::vector<std::uint32_t>& children = source.behaviors[graph].children;
    const auto on = [&](std::uint32_t io) { return host_.active(*in.records.ios[io]); };
    masks = {};
    for (std::size_t k = 0; k < children.size(); ++k) {
        if (k == but)
            continue;
        const std::uint32_t flags = host_.flags(*in.records.behaviors[children[k]]);
        const std::vector<std::uint32_t>& outputs = source.behaviors[children[k]].outputs;
        if ((flags & bf::Reserved0) != 0 || std::any_of(outputs.begin(), outputs.end(), on))
            return false;
        if (k < own::ChildMasks::Children) {
            masks.active |= std::uint64_t{(flags & bf::Active) != 0} << k;
            masks.waiting |= std::uint64_t{(flags & bf::WaitsForMessage) != 0} << k;
        }
    }
    Behavior& record = *in.records.behaviors[graph];
    bool known = true;
    host_.each_delayed(record, [&](const Link* l) {
        known = known && (wide ? wide->delays.contains(l) : queued_by_body(in, graph, l));
    });
    return known && host_.empty(record);
}

// Reads where a graph stands, passing over child `but`, from the flags of its
// children, whatever the masks say. False when no body
// starts from there: something is left on the stack or on a child's output, the
// delayed list holds a link no arc of the body fires, or, of a host that is told
// of every writer, a link with a delay of 1 has another countdown than 0 or 1.
template <typename Host>
bool Executor<Host>::look(const Instance<Host>& in, const Linked& linked, Rest& rest, own::ChildMasks& masks,
                          std::uint32_t but) {
    const Body& body = *linked.body;
    if (!nothing_left(in, linked.procedure->graph, masks, but, linked.wide.get()))
        return false;
    rest.input = input_on(in, body);
    if constexpr (!OwnsState<Host>) {  // else the tail goes by what the countdown says
        Behavior& graph = *in.records.behaviors[linked.procedure->graph];
        for (const Body::Delay& d : body.delays) {
            if (in.compiled->source.links[d.link].delay != 1)
                continue;
            Link& l = *in.records.links[d.link];
            const std::int32_t countdown = host_.countdown(l);
            bool listed = false;
            host_.each_delayed(graph, [&](const Link* x) { listed |= x == &l; });
            if (countdown < 0 || countdown > 1 ||
                listed != ((host_.marks(l) & program::link_old_flags::InDelayedList) != 0))
                return false;
        }
    }
    return true;
}

// Of the check mode.
template <typename Host>
void Executor<Host>::check_rest(const Instance<Host>& in, const Linked& linked, const Rest& rest,
                                const own::ChildMasks& masks, std::uint32_t but) {
    if (linked.wide) {
        namespace bf = program::behavior_flags;
        [[maybe_unused]] const auto& graph = *in.records.behaviors[linked.procedure->graph];
        for (std::uint32_t n = 0; n < linked.children.size(); ++n) {
            if (n == but)
                continue;
            [[maybe_unused]] const auto flags = host_.flags(*linked.children[n].record);
            if constexpr (OwnsState<Host>) {
                const auto w = n / own::ChildMasks::Children;
                if (graph.record->shape.masks > 1 &&
                    (graph.index->active.has(w) != (graph.masks[w].active != 0) ||
                     graph.index->waiting.has(w) != (graph.masks[w].waiting != 0)))
                    ++wrong_rests_;
            } else if (linked.wide->active.has(n) != ((flags & bf::Active) != 0) ||
                       linked.wide->waiting.has(n) != ((flags & bf::WaitsForMessage) != 0)) {
                ++wrong_rests_;
            }
        }
        Rest now;
        own::ChildMasks seen;
        if (!look(in, linked, now, seen, but) || (!OwnsState<Host> && now.input != rest.input))
            ++wrong_rests_;
        return;
    }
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
    if (linked.wide) {
        linked.wide->first.clear();
        linked.wide->queued.clear();
        linked.wide->stack.clear();
        linked.wide->late.clear();
    }
    if constexpr (OwnsState<Host>) {
        rest.input = (!linked.wide || !linked.index->can_scan) && host_.any_input(behavior);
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
        for (const auto w : linked.fired_words)
            linked.fired[w] = 0;
        linked.fired_words.clear();
        rest.marks = Rest::Marks::Owed;
    }
    linked.walked.clear();
    return true;
}

// The marks of the arcs that fired, on or off.
template <typename Host>
void Executor<Host>::mark(const Instance<Host>& in, const Linked& linked, bool on) {
    const std::uint32_t triggered = program::link_old_flags::TriggeredThisFrame;
    for (const auto w : linked.fired_words)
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
    if constexpr (OwnsState<Host>) {
        if (linked.wide && linked.index->can_scan) {
            if (check_ && linked.index->all_outputs && host_.empty(*in.records.behaviors[linked.procedure->graph]))
                ++generic_.bulk;
            linked.rest.start = host_.ready(in, linked) ? Rest::Start::Body : Rest::Start::Generic;
            return;
        }
    }
    own::ChildMasks seen;
    linked.rest.start = look(in, linked, linked.rest, seen) ? Rest::Start::Body : Rest::Start::Generic;
    if constexpr (!OwnsState<Host>) {
        linked.masks = seen;
        if (linked.wide && linked.rest.start == Rest::Start::Body) {
            for (std::uint32_t n = 0; n < linked.children.size(); ++n) {
                const auto flags = host_.flags(*linked.children[n].record);
                linked.wide->active.set(n, (flags & program::behavior_flags::Active) != 0);
                linked.wide->waiting.set(n, (flags & program::behavior_flags::WaitsForMessage) != 0);
            }
        }
    }
}

template <typename Host>
bool Executor<Host>::all_at_rest(Instance<Host>& in) {
    ++generic_.looks;
    if (!in.code)  // only native code has run it, and every graph of that could have a body
        return std::ranges::all_of(in.compiled->outline.graphs, [&](const Outline::Graph& graph) {
            own::ChildMasks seen;
            return nothing_left(in, graph.behavior, seen, None);
        });
    if (in.index) {
        in.index->dirty.each([&](std::uint32_t p) {
            auto& b = in.bodies[p];
            if (!b.code.empty()) {
                if (b.rest.start != Rest::Start::Body)
                    store_rest(in, b);
                if (b.rest.start == Rest::Start::Body)
                    in.index->dirty.set(p, false);
            }
        });
        return in.index->dirty.empty();
    }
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
    if (in.index) {
        in.index->dirty.set(static_cast<std::uint32_t>(&linked - in.bodies.data()), linked.rest.start != Rest::Start::Body);
        return;  // owned inputs are read at entry, and children settle on their own returns
    }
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
    if constexpr (KeepsMarks<Host>)
        for (Linked& b : in.bodies)
            settle(in, b);
    std::size_t late_end = late_.size();
    for (std::size_t i = frames_.size(); i-- > 0;) {
        Frame<Host>& f = frames_[i];
        if (f.instance == &in) {
            in.since = Since::Ran;  // and goes on running
            if (f.native && header(in).changed == 0) {
                need_code(in);
                const ChildAt at = in.code->parent[header(in).at];
                open_outputs(in, at, in.native->interrupted());
                write_out_native(in, at.graph);
            }
            if (f.body)
                write_out(f, late_end);
        }
        late_end = f.late;
    }
}

// Reserved0 is on for what the stack holds.
template <typename Host>
void Executor<Host>::put_stack(const Linked& linked, Behavior& graph, std::uint64_t first, const std::uint8_t* queue,
                               std::size_t depth) {
    const auto push = [&](std::size_t child) {
        Behavior& b = *linked.children[child].record;
        host_.add_flags(b, program::behavior_flags::Reserved0);
        host_.push(graph, b);
    };
    host_.clear_stack(graph);
    while (first != 0) {
        const int top = 63 - std::countl_zero(first);
        push(static_cast<std::size_t>(top));
        first &= ~(std::uint64_t{1} << top);
    }
    for (std::size_t i = 0; i < depth; ++i)
        push(queue[i]);
}

template <typename Host>
void Executor<Host>::put_stack(const Linked& linked, Behavior& graph, const WideQueue& queue) {
    const auto push = [&](std::uint32_t n) {
        Behavior& child = *linked.children[n].record;
        host_.add_flags(child, program::behavior_flags::Reserved0);
        host_.push(graph, child);
    };
    host_.clear_stack(graph);
    queue.first.each(push, true);
    for (const auto n : queue.stack)
        push(n);
}

// All a body in progress owes; its fired links with a delay of 1 are
// late_[f.late, late_end).
template <typename Host>
void Executor<Host>::write_out(Frame<Host>& f, std::size_t late_end) {
    const Linked& linked = *f.linked;
    settle(*f.instance, *f.linked);
    if (f.kernel)
        leave_open(linked, linked.children[f.child_number], std::exchange(f.kernel->opened, 0));
    if (linked.wide)
        put_stack(linked, *f.graph, *linked.wide);
    else
        put_stack(linked, *f.graph, f.first, f.queue, f.depth);
    for (std::size_t i = f.late; i < late_end; ++i)
        host_.queue_link(*f.graph, *f.instance->records.links[linked.body->delays[late_[i]].link]);
    f.next = f.child ? linked.procedure->subs[f.child_number].after : linked.procedure->loop;
    f.body = false;
    f.linked->rest.marks = Rest::Marks::Any;
    ++generic_.written_out;
}

// The same of native code, for `graph` and every graph around it: what it has in the block. From here on it leaves
// each of them as soon as their child is over (native::Header::changed).
template <typename Host>
void Executor<Host>::write_out_native(const Instance<Host>& in, std::uint32_t graph) {
    const std::vector<Body>& bodies = in.code->bodies;
    native_children_.assign(bodies.size(), {});
    ChildAt running = in.code->parent[header(in).at];
    header(in).changed = 1;
    for (;;) {
        const Linked& linked = in.bodies[graph];
        Behavior& record = *in.records.behaviors[linked.procedure->graph];
        if (linked.wide) {
            put_stack(linked, record, *linked.wide);  // delays are already in the graph's countdowns
        } else {
            const native::Queue& q = queue(in, graph);
            put_stack(linked, record, q.first, q.child, q.depth);
            for (std::uint64_t late = q.late; late != 0; late &= late - 1)
                host_.queue_link(record, *in.records.links[linked.body->delays[static_cast<std::size_t>(std::countr_zero(late))].link]);
        }
        if (running.graph == graph)
            native_children_[graph] = host_.id(*linked.children[running.child].record);
        if (graph == 0)
            return;
        running = in.code->parent[linked.procedure->graph];
        graph = running.graph;
    }
}

template <typename Host>
void Executor<Host>::open_outputs(const Instance<Host>& in, ChildAt at, std::uint64_t opened) {
    const std::uint32_t behavior = in.code->bodies[at.graph].children[at.child].behavior;
    if (!host_.lives(*in.records.behaviors[behavior]))
        return;
    const std::vector<std::uint32_t>& outputs = in.compiled->source.behaviors[behavior].outputs;
    for (; opened != 0; opened &= opened - 1)
        host_.set_active(*in.records.ios[outputs[static_cast<std::size_t>(std::countr_zero(opened))]], true);
}

template <typename Host>
void Executor<Host>::leave_native(std::uint32_t graph) {
    Instance<Host>& in = *frames_.back().instance;
    if (header(in).changed == 0) {
        need_code(in);
        write_out_native(in, graph);
    }
    forget(in);
}

template <typename Host>
void Executor<Host>::resume_native(std::uint32_t graph, std::uint32_t child, std::uint64_t opened, bool again) {
    const bool taken_out = frames_.back().next == StopPosition;
    const std::int32_t limit = frames_.back().limit;
    Instance<Host>& in = *frames_.back().instance;
    Linked& linked = in.bodies[graph];
    Frame<Host>& f = frames_.emplace_back();
    f.instance = &in;
    f.linked = &linked;
    f.graph = in.records.behaviors[linked.procedure->graph];
    f.limit = limit;
    f.timing = host_.timing();
    f.late = late_.size();
    f.pops = linked.wide ? linked.wide->calls : queue(in, graph).calls;
    f.next = linked.procedure->loop;
    if (child != None) {
        if (!linked.wide)
            ++f.pops;
        f.child = native_children_[graph];
        f.next = linked.procedure->subs[child].after;
        // It was on when it started; if somebody switched it off since, asking to be run again does not switch it on.
        if (Behavior& b = *linked.children[child].record; !again && host_.lives(b))
            leave_on(b, false);
        open_outputs(in, {graph, child}, opened);
    }
    if (taken_out)
        f.next = StopPosition;
}

template <typename Host>
void Executor<Host>::forget(Instance<Host>& in, const void* touched) {
    using Since = typename Instance<Host>::Since;
    if (in.index && touched) {
        // Owner notifications precede the store. Even a second notice can name a different child.
        if (const auto it = in.index->locations.find(touched); it != in.index->locations.end()) {
            write_out(in);
            in.at_rest = false;
            for (Linked* b : {it->second.parent, it->second.graph}) {
                if (!b || b->code.empty())
                    continue;
                if (b == it->second.parent)
                    b->index->touched(touched);
                b->rest.start = Rest::Start::Look;
                in.index->dirty.set(static_cast<std::uint32_t>(b - in.bodies.data()), true);
            }
            return;
        }
    }
    if (in.since == Since::Forgotten)
        return;
    write_out(in);
    if (in.since == Since::Written)
        in.since = Since::Forgotten;
    in.at_rest = false;
    for (Linked& b : in.bodies) {
        if (in.index) {
            b.index->all_outputs = true;
            in.index->dirty.set(static_cast<std::uint32_t>(&b - in.bodies.data()), true);
        }
        if (b.rest.start == Rest::Start::Body)
            b.rest.start = Rest::Start::Look;
        b.rest.marks = Rest::Marks::Any;
    }
}

}  // namespace reck2::lean
