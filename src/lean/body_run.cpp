// Runs bodies (body.hpp; docs/spec/lean-code.md section 8).

#include <algorithm>
#include <bit>
#include <cstddef>

#include "reck2/lean/executor.hpp"
#include "reck2/program/flags.hpp"

namespace reck2::lean {

namespace bf = program::behavior_flags;
namespace of = program::object_flags;

namespace {

constexpr std::uint64_t bit(std::uint32_t n) {
    return std::uint64_t{1} << n;
}

void put(std::uint64_t& word, std::uint32_t n, bool on) {
    word = (word & ~bit(n)) | std::uint64_t{on} << n;
}

void switch_on(const LinkedBody& linked, std::uint64_t& active, std::uint32_t child, state::IoRecord& io) {
    io.bits |= of::IoActive;
    if ((active & bit(child)) == 0) {
        active |= bit(child);
        linked.children[child].record->flags |= bf::Active;
    }
}

}  // namespace

// Runs the top frame's body, and the bodies above and below it, as long as the
// top frame has one. True: frame `base` returned.
template <bool Checked>
bool Executor::run_body(std::size_t base) {
    for (;;) {
        Frame* f = &frames_.back();
        if (!f->body)
            return false;
        LinkedBody& linked = *f->linked;
        const LinkedBody::Instr* const code = linked.code.data();
        const LinkedBody::Child* const children = linked.children.data();
        std::uint64_t* const fired = linked.fired.data();
        // The frame's, in registers from call to call.
        std::uint64_t first = f->first;
        std::uint64_t queued = f->queued;
        std::uint64_t active = f->active;
        std::uint32_t depth = f->depth;
        const auto save = [&] {
            f->first = first;
            f->queued = queued;
            f->active = active;
            f->depth = static_cast<std::uint8_t>(depth);
        };
        // On the stack: on top among equal priorities, else as
        // FindNextBehaviorsToExecute inserts (ck-scheduling.md 2.3).
        const auto queue = [&](std::uint8_t child) {
            std::uint32_t at = depth++;
            if (!linked.body->flat)
                for (; at > 0 && children[child].priority < children[f->queue[at - 1]].priority; --at)
                    f->queue[at] = f->queue[at - 1];
            f->queue[at] = child;
            queued |= bit(child);
        };
        // The call of f->child is over: what it left of its own.
        const auto returned = [&] {
            const LinkedBody::Child& c = children[f->child_number];
            const std::uint32_t flags = c.record->flags;
            put(active, f->child_number, (flags & bf::Active) != 0);
            put(f->waiting, f->child_number, (flags & bf::WaitsForMessage) != 0);
            f->child = {};
            return code + c.segment;
        };

        const LinkedBody::Instr* pc = f->child ? returned() : code + f->next;
        for (bool in_frame = true; in_frame;) {
            const LinkedBody::Instr& i = *pc++;
            switch (i.op) {
            case BodyOp::Test:
                if ((static_cast<const state::IoRecord*>(i.at)->bits & of::IoActive) == 0)
                    pc = code + i.skip;
                break;
            case BodyOp::Out: {
                state::IoRecord& io = *static_cast<state::IoRecord*>(i.at);
                if ((io.bits & of::IoActive) == 0) {
                    pc = code + i.skip;
                    break;
                }
                io.bits &= ~of::IoActive;
                fired[i.arc / 64] |= bit(i.arc % 64);
                break;
            }
            case BodyOp::Want:
                switch_on(linked, active, i.bit, *static_cast<state::IoRecord*>(i.at));
                if (((first | queued) & bit(i.bit)) == 0)
                    queue(i.bit);
                break;
            case BodyOp::Wake:
                switch_on(linked, active, i.bit, *static_cast<state::IoRecord*>(i.at));
                break;
            case BodyOp::Input:
                static_cast<LinkedBody*>(i.at)->rest.input = true;
                break;
            case BodyOp::SelfOut:
                static_cast<state::IoRecord*>(i.at)->bits |= of::IoActive;
                break;
            case BodyOp::Late:
                // Due at the tail of this very Execute.
                if (std::find(late_.begin() + f->late, late_.end(), i.skip) == late_.end())
                    late_.push_back(i.skip);
                break;
            case BodyOp::Long:  // the list keeps the order they fired in
                for (std::size_t n = f->late; n < late_.size(); ++n)
                    interp_.queue_link(*f->graph, *f->instance->records.links[linked.body->delays[late_[n]].link]);
                late_.resize(f->late);
                interp_.queue_link(*f->graph, *static_cast<state::LinkRecord*>(i.at));
                break;
            case BodyOp::Begin:
                first = active;
                if (!linked.body->flat)  // a priority may put one between them
                    for (; first != 0; first &= ~bit(f->queue[depth - 1])) {
                        f->queue[depth++] = static_cast<std::uint8_t>(63 - std::countl_zero(first));
                        queued |= bit(f->queue[depth - 1]);
                    }
                [[fallthrough]];
            case BodyOp::Next: {
                const bool done = (first | queued) == 0;
                // What follows the loop limit is the generic code's.
                if ((!done && f->pops > f->limit) || (Checked && leave_here())) {
                    save();
                    write_out(*f, late_.size());
                    return false;
                }
                if (done) {
                    f->active = active;
                    tail(*f);
                    result_ = f->result;
                    frames_.pop_back();
                    if (frames_.size() == base)
                        return true;
                    interp_.leave();
                    in_frame = false;
                    break;
                }
                ++f->pops;
                std::uint32_t number = 0;
                if (depth != 0) {
                    number = f->queue[--depth];
                    queued &= ~bit(number);
                } else {
                    number = static_cast<std::uint32_t>(std::countr_zero(first));
                    first &= first - 1;
                }
                const LinkedBody::Child& child = children[number];
                f->child = child.record->id;
                f->child_number = static_cast<std::uint8_t>(number);
                save();
                if (child.graph) {
                    if (interp_.enter(*child.record)) {
                        push(*f->instance, *child.graph, *child.record, false);
                        in_frame = false;
                    } else {
                        pc = returned();  // too deep: it did nothing
                    }
                    break;
                }
                if constexpr (Checked)
                    check_top();
                interp_.execute_block(*child.record, *child.function);
                f = &frames_.back();  // the call may have moved it
                if constexpr (Checked) {
                    check_top();
                    if (f->body) {
                        check_rest(*f->instance, *f->linked,
                                   {Rest::Start::Body, Rest::Marks::Any, f->active, f->waiting, false},
                                   f->child_number);
                        if (leave_here())
                            write_out(*f, late_.size());
                    }
                }
                if (!f->body)
                    return false;
                pc = returned();
                break;
            }
            }
        }
    }
}

// CheckBehaviorActivity (2.5), and where the graph stands now.
void Executor::tail(Frame& f) {
    LinkedBody& linked = *f.linked;
    Rest& rest = linked.rest;
    const std::vector<Body::Delay>& delays = linked.body->delays;
    const Records& at = f.instance->records;
    rest.start = Rest::Start::Body;
    rest.input = false;
    const auto open = [&](const Body::Delay& d) {
        if (d.child != None)
            switch_on(linked, f.active, d.child, *at.ios[d.io]);
        else if (d.io != None)
            at.ios[d.io]->bits |= of::IoActive;
        if (d.input)
            linked.children[d.child].graph->rest.input = true;
    };
    for (std::size_t n = f.late; n < late_.size(); ++n) {
        const Body::Delay& d = delays[late_[n]];
        at.links[d.link]->countdown = 0;
        open(d);
    }
    late_.resize(f.late);
    if (!f.graph->delayed.empty()) {
        for (const program::LinkId l : f.graph->delayed)
            linked.walked.push_back(delay_number(*f.instance, *linked.body, l));
        interp_.walk_delayed(*f.graph);
        for (const std::uint32_t n : linked.walked)
            if (at.links[delays[n].link]->countdown == 0)
                open(delays[n]);  // the walk has, but the body is to know
    }
    rest.active = f.active;
    rest.waiting = f.waiting;
    const bool active = (f.active | f.waiting) != 0 || !f.graph->delayed.empty();
    if (active != ((f.graph->flags & bf::Active) != 0))
        f.graph->flags ^= bf::Active;
}

template bool Executor::run_body<true>(std::size_t);
template bool Executor::run_body<false>(std::size_t);

}  // namespace reck2::lean
