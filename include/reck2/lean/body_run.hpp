#pragma once

// Runs bodies (body.hpp; docs/spec/lean-code.md section 8): a part of the
// executor, included by executor.hpp.

#include <algorithm>
#include <bit>
#include <cstddef>
#include <cstdint>

#include "reck2/lean/executor.hpp"
#include "reck2/program/flags.hpp"

namespace reck2::lean {

template <typename Host>
void Executor<Host>::switch_on([[maybe_unused]] const Linked& linked, std::uint64_t& active, std::uint32_t child, Io& io) {
    host_.set_active(io, true);
    if constexpr (!OwnsState<Host>)  // else its flag is the bit, which has a word before anybody looks
        if ((active & child_bit(child)) == 0)
            host_.add_flags(*linked.children[child].record, program::behavior_flags::Active);
    active |= child_bit(child);
}

// Runs the top frame's body, and the bodies above and below it, as long as the
// top frame has one. True: frame `base` returned.
template <typename Host>
template <bool Checked, bool Wide>
bool Executor<Host>::run_body(std::size_t base) {
    namespace bf = program::behavior_flags;
    for (;;) {
        Frame<Host>* f = &frames_.back();
        if (!f->body)
            return false;
        Linked& linked = *f->linked;
        const typename Linked::Instr* const code = linked.code.data();
        const typename Linked::Child* const children = linked.children.data();
        [[maybe_unused]] WideQueue* const wide = linked.wide.get();
        const auto fire = [&]([[maybe_unused]] std::uint32_t arc) {
            if constexpr (KeepsMarks<Host>) {
                auto& word = linked.fired[arc / 64];
                if (!word)
                    linked.fired_words.push_back(arc / 64);
                word |= child_bit(arc % 64);
            }
        };
        own::ChildMasks& home = masks(linked, *f->graph);
        // The frame's and the word of the children that are on, in registers from call to call.
        std::uint64_t first = f->first;
        std::uint64_t queued = f->queued;
        std::uint64_t active = home.active;
        std::uint32_t depth = f->depth;
        std::uint64_t opened = 0;  // by the last call, if it was by a kernel
        const auto save = [&] {
            if constexpr (!Wide) {
                f->first = first;
                f->queued = queued;
                home.active = active;
                f->depth = depth;
            }
        };
        const auto wake = [&](std::uint32_t child, Io& io) {
            if constexpr (Wide) {
                host_.set_active(io, true);
                host_.add_flags(*children[child].record, bf::Active);
                if constexpr (!OwnsState<Host>)
                    wide->active.set(child, true);
            } else {
                switch_on(linked, active, child, io);
            }
        };
        // On top among equals, otherwise insert by priority (ck-scheduling.md 2.3).
        const auto queue = [&](std::uint32_t child) {
            if constexpr (Wide) {
                wide->want(child, children, linked.flat);
            } else if (!((first | queued) & child_bit(child))) {
                std::uint32_t at = depth++;
                if (!linked.flat)
                    for (; at > 0 && children[child].priority < children[f->queue[at - 1]].priority; --at)
                        f->queue[at] = f->queue[at - 1];
                f->queue[at] = static_cast<std::uint8_t>(child);
                queued |= child_bit(child);
            }
        };
        // The call of f->child is over. What an ordinary one left of its own:
        const auto put = [&](std::uint64_t& word, bool on) {
            word = (word & ~child_bit(f->child_number)) | std::uint64_t{on} << f->child_number;
        };
        const auto read_flags = [&] {
            if constexpr (OwnsState<Host>) {
                if constexpr (!Wide)
                    active = home.active;
            } else {
                const std::uint32_t flags = host_.flags(*children[f->child_number].record);
                if constexpr (Wide) {
                    wide->active.set(f->child_number, (flags & bf::Active) != 0);
                    wide->waiting.set(f->child_number, (flags & bf::WaitsForMessage) != 0);
                } else {
                    put(active, (flags & bf::Active) != 0);
                    put(home.waiting, (flags & bf::WaitsForMessage) != 0);
                }
            }
        };
        const auto after = [&] {
            f->child = {};
            return code + children[f->child_number].segment;
        };

        const typename Linked::Instr* pc = code + f->next;
        if (f->child) {
            read_flags();
            pc = after();
        }
        for (bool in_frame = true; in_frame;) {
            if constexpr (Wide && OwnsState<Host>) {
                if (pc->op == BodyOp::Out && pc > code + linked.begin && linked.index->can_scan) {
                    const auto& b = *children[f->child_number].record;
                    if (b.record->shape.outputs > own::SparseSet::Width)
                        pc = code + host_.output_segment(*linked.index, b).body;
                }
            }
            const typename Linked::Instr& i = *pc++;
            switch (i.op) {
            case BodyOp::Test:
                if (!host_.active(*static_cast<Io*>(i.at)))
                    pc = code + i.skip;
                break;
            case BodyOp::Out: {
                Io& io = *static_cast<Io*>(i.at);
                if (!host_.active(io)) {
                    pc = code + i.skip;
                    break;
                }
                host_.set_active(io, false);
                fire(i.arc);
                break;
            }
            case BodyOp::Opened:
                if ((opened & child_bit(i.bit)) == 0)
                    pc = code + i.skip;
                else
                    fire(i.arc);
                break;
            case BodyOp::Want:
                wake(i.bit, *static_cast<Io*>(i.at));
                queue(i.bit);
                break;
            case BodyOp::Wake:
                wake(i.bit, *static_cast<Io*>(i.at));
                break;
            case BodyOp::Input:
                static_cast<Linked*>(i.at)->rest.input = true;
                break;
            case BodyOp::SelfOut:
                host_.set_active(*static_cast<Io*>(i.at), true);
                break;
            case BodyOp::Late:
                // Due at the tail of this very Execute.
                if constexpr (Wide && OwnsState<Host>) {
                    // Only the countdown is observable. The indexed walk includes this firing.
                    host_.queue_link(*f->graph, *static_cast<Link*>(i.at));
                } else if constexpr (Wide) {
                    if (!wide->late.has(i.skip)) {
                        wide->late.set(i.skip, true);
                        late_.push_back(i.skip);
                    }
                } else if (std::find(late_.begin() + static_cast<std::ptrdiff_t>(f->late), late_.end(), i.skip) == late_.end()) {
                    late_.push_back(i.skip);
                }
                break;
            case BodyOp::Long:  // the list keeps the order they fired in
                for (std::size_t n = f->late; n < late_.size(); ++n)
                    host_.queue_link(*f->graph, *f->instance->records.links[linked.body->delays[late_[n]].link]);
                late_.resize(f->late);
                if constexpr (Wide && KeepsMarks<Host>)
                    wide->late.clear();
                host_.queue_link(*f->graph, *static_cast<Link*>(i.at));
                break;
            case BodyOp::Begin:
                if constexpr (Wide) {
                    if constexpr (OwnsState<Host>) {
                        f->graph->active_words([&](std::uint32_t w) {
                            if constexpr (Checked)
                                ++generic_.words;
                            wide->first.put(w, f->graph->masks[w].active);
                        });
                    } else {
                        wide->active.each([&](std::uint32_t n) { wide->first.set(n, true); });
                    }
                    wide->begin(linked.flat);
                } else {
                    first = active;
                    if (!linked.flat)  // a priority may put one between them
                        for (; first != 0; first &= ~child_bit(f->queue[depth - 1])) {
                            f->queue[depth++] = static_cast<std::uint8_t>(63 - std::countl_zero(first));
                            queued |= child_bit(f->queue[depth - 1]);
                        }
                }
                [[fallthrough]];
            case BodyOp::Next: {
                const bool done = Wide ? wide->first.empty() && wide->stack.empty() : (first | queued) == 0;
                // What follows the loop limit is the generic code's.
                if ((!done && f->pops > f->limit) || (Checked && leave_here())) {
                    save();
                    write_out(*f, late_.size());
                    return false;
                }
                if (done) {
                    save();
                    tail(*f);
                    result_ = f->result;
                    if (frames_.size() > base + 1)
                        host_.leave(*f->graph, *frames_[frames_.size() - 2].graph, f->timing);
                    frames_.pop_back();
                    if (frames_.size() == base)
                        return true;
                    in_frame = false;
                    break;
                }
                ++f->pops;
                std::uint32_t number = 0;
                if constexpr (Wide) {
                    number = wide->pop();
                } else if (depth != 0) {
                    number = f->queue[--depth];
                    queued &= ~child_bit(number);
                } else {
                    number = static_cast<std::uint32_t>(std::countr_zero(first));
                    first &= first - 1;
                }
                const typename Linked::Child& child = children[number];
                f->child = host_.id(*child.record);
                f->child_number = number;
                save();
                if (child.graph) {
                    if (host_.enter(*child.record)) {
                        push(*f->instance, *child.graph, *child.record, false);
                        in_frame = false;
                    } else {
                        read_flags();  // it did nothing
                        pc = after();
                    }
                    break;
                }
                if constexpr (Checked)
                    check_top();
                KernelResult result;
                bool ran = false;
                if (child.kernel) {
                    f->kernel = &result;
                    ran = run_kernel(child.block, result);
                    f = &frames_.back();
                    f->kernel = nullptr;
                }
                if (!ran)
                    call(child.block, *f->graph);
                f = &frames_.back();  // the call may have moved it
                if constexpr (Checked)
                    check_top();
                if (f->body) {
                    [[maybe_unused]] const std::uint64_t known = active;
                    if (ran) {
                        if constexpr (!Wide)
                            put(active, result.again);
                        else if constexpr (!OwnsState<Host>)
                            wide->active.set(number, result.again);
                    } else {
                        read_flags();
                        if (child.kernel)
                            result.opened = collect(linked, child);
                    }
                    if constexpr (Checked) {
                        // After a kernel call no output of the child is on either.
                        check_rest(*f->instance, *f->linked,
                                   {Rest::Start::Body, Rest::Marks::Any, false},
                                   Wide ? home : own::ChildMasks{(known & ~child_bit(number)) | (active & child_bit(number)), home.waiting},
                                   child.kernel ? None : number);
                        if (leave_here())
                            write_out(*f, late_.size());
                    }
                }
                if (!f->body) {
                    leave_open(linked, child, result.opened);
                    return false;
                }
                opened = result.opened;
                pc = after();
                break;
            }
            }
        }
    }
}

// Off the ports, as the test of an output takes them.
template <typename Host>
std::uint64_t Executor<Host>::collect(const Linked& linked, const typename Linked::Child& child) {
    const typename Linked::Instr* const code = linked.code.data();
    std::uint64_t opened = 0;
    for (const auto* i = code + child.segment; i->op == BodyOp::Opened; i = code + i->skip) {
        Io& io = *static_cast<Io*>(i->at);
        if (host_.active(io)) {
            host_.set_active(io, false);
            opened |= child_bit(i->bit);
        }
    }
    return opened;
}

// For the generic code, which looks at the ports.
template <typename Host>
void Executor<Host>::leave_open(const Linked& linked, const typename Linked::Child& child, std::uint64_t opened) {
    const typename Linked::Instr* const code = linked.code.data();
    for (const auto* i = code + child.segment; i->op == BodyOp::Opened; i = code + i->skip)
        if ((opened & child_bit(i->bit)) != 0)
            host_.set_active(*static_cast<Io*>(i->at), true);
}

// CheckBehaviorActivity (2.5), and where the graph stands now.
template <typename Host>
void Executor<Host>::tail(Frame<Host>& f) {
    Linked& linked = *f.linked;
    Rest& rest = linked.rest;
    own::ChildMasks& home = masks(linked, *f.graph);
    std::uint64_t on = home.active;
    const std::vector<Body::Delay>& delays = linked.body->delays;
    const Records<Host>& at = f.instance->records;
    rest.start = Rest::Start::Body;
    rest.input = false;
    if constexpr (OwnsState<Host>) {
        if (linked.wide) {
            host_.walk_delayed(*f.graph, check_ ? &generic_ : nullptr);
            leave_on(*f.graph, host_.any_child(*f.graph) || host_.any_delayed(*f.graph));
            return;
        }
    }
    const auto open = [&](const Body::Delay& d) {
        if (d.child != None && linked.wide) {
            host_.set_active(*at.ios[d.io], true);
            host_.add_flags(*linked.children[d.child].record, program::behavior_flags::Active);
            linked.wide->active.set(d.child, true);
        } else if (d.child != None)
            switch_on(linked, on, d.child, *at.ios[d.io]);
        else if (d.io != None)
            host_.set_active(*at.ios[d.io], true);
        if (d.input)
            linked.children[d.child].graph->rest.input = true;
    };
    for (std::size_t n = f.late; n < late_.size(); ++n) {
        const Body::Delay& d = delays[late_[n]];
        if (host_.pass_delayed(*at.links[d.link]))
            open(d);
        else
            host_.queue_link(*f.graph, *at.links[d.link]);
    }
    late_.resize(f.late);
    if (linked.wide)
        linked.wide->late.clear();
    // A body starts only where no other link waits (look()). The countdowns have one home, the links' own words.
    const auto any_delayed = [&] { return !delays.empty() && host_.any_delayed(*f.graph); };
    if (any_delayed()) {
        host_.each_delayed(*f.graph, [&](const Link* l) {
            linked.walked.push_back(linked.wide ? linked.wide->delays.at(l) : delay_number(*f.instance, *linked.body, l));
        });
        host_.walk_delayed(*f.graph);
        for (const std::uint32_t n : linked.walked)
            if (host_.countdown(*at.links[delays[n].link]) == 0)
                open(delays[n]);  // the walk has, but the body is to know
    }
    if (linked.wide) {
        leave_on(*f.graph, !linked.wide->active.empty() || !linked.wide->waiting.empty() || any_delayed());
    } else {
        home.active = on;
        leave_on(*f.graph, (on | home.waiting) != 0 || any_delayed());
    }
}

}  // namespace reck2::lean
