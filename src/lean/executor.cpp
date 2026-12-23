#include "reck2/lean/executor.hpp"

#include <algorithm>
#include <cstdint>
#include <functional>
#include <utility>

#include "reck2/program/flags.hpp"

namespace reck2::lean {

using program::BehaviorId;
namespace of = program::object_flags;

bool Instance::uses(std::span<const void* const> changed) const {
    const auto any = [changed](const auto& list) {
        return std::any_of(list.begin(), list.end(), [changed](const void* record) {
            return std::binary_search(changed.begin(), changed.end(), record, std::less<>());
        });
    };
    return any(records.behaviors) || any(records.ios) || any(records.links);
}

namespace {

void link_body(Instance& in, std::uint32_t procedure) {
    LinkedBody& linked = in.bodies[procedure];
    linked.procedure = procedure;
    linked.rest.start = Rest::Start::Generic;
    if (in.compiled->code.bodies.empty())
        return;
    const Body& body = in.compiled->code.bodies[procedure];
    linked.body = &body;
    if (body.refusal != Refusal::No)
        return;
    linked.rest.start = Rest::Start::Look;
    linked.fired.resize((body.arcs.size() + 63) / 64);
    for (const Body::Child& c : body.children)
        linked.children.push_back({in.records.behaviors[c.behavior], in.functions[c.behavior],
                                   c.procedure == None ? nullptr : &in.bodies[c.procedure], c.priority, c.segment});
    for (const BodyInstr& i : body.code) {
        LinkedBody::Instr& to =
            linked.code.emplace_back(LinkedBody::Instr{i.op, i.bit, static_cast<std::uint16_t>(i.arc), i.skip, nullptr});
        switch (i.op) {
        case BodyOp::Test:
        case BodyOp::Out:
        case BodyOp::Want:
        case BodyOp::Wake:
        case BodyOp::SelfOut:
            to.at = in.records.ios[i.a];
            break;
        case BodyOp::Input:
            to.at = linked.children[i.bit].graph;
            break;
        case BodyOp::Late:
            to.skip = i.a;
            break;
        case BodyOp::Long:
            to.at = in.records.links[body.delays[i.a].link];
            break;
        case BodyOp::Begin:
        case BodyOp::Next:
            break;
        }
    }
}

}  // namespace

Instance link(std::shared_ptr<const Compiled> compiled, Records records, interp::Interpreter& interp) {
    Instance in;
    in.compiled = std::move(compiled);
    in.records = std::move(records);
    in.functions.resize(in.records.behaviors.size());
    for (const std::uint32_t b : in.compiled->code.blocks)
        in.functions[b] = interp.function_of(*in.records.behaviors[b]);
    in.bodies.resize(in.compiled->code.procedures.size());
    for (std::uint32_t p = 0; p < in.bodies.size(); ++p)
        link_body(in, p);
    return in;
}

void Executor::start(Instance& instance, state::BehaviorRecord& graph, bool generic) {
    push(instance, instance.bodies[0], graph, generic);
}

void Executor::push(Instance& instance, LinkedBody& linked, state::BehaviorRecord& graph, bool generic) {
    ++executes_;
    if (registers_.size() < instance.compiled->code.registers)
        registers_.resize(instance.compiled->code.registers);  // a body may go on in the generic code
    Frame& f = frames_.emplace_back();
    f.instance = &instance;
    f.linked = &linked;
    f.procedure = &instance.compiled->code.procedures[linked.procedure];
    f.graph = &graph;
    f.limit = interp_.max_iterations();
    f.late = static_cast<std::uint32_t>(late_.size());
    const Rest& rest = linked.rest;
    if (linked.code.empty())
        ++generic_.refused;
    else if (generic)
        ++generic_.called;
    else if (ready(instance, linked)) {
        f.body = true;
        f.next = rest.input ? linked.body->scan : linked.body->begin;
        f.active = rest.active;
        f.waiting = rest.waiting;
        return;
    }
    f.next = f.procedure->scan;
    linked.rest.marks = Rest::Marks::Any;  // the scan takes back those there are
}

// The list may still hold a link that an edit moved to another graph while it
// counts down: news to the instances that have it and the behaviour it opens.
void Executor::walk_generic(state::BehaviorRecord& graph) {
    const state::Store& store = interp_.store();
    for (const program::LinkId id : graph.delayed) {
        const state::LinkRecord* const l = store.link(id);
        if (!l || std::find(graph.links.begin(), graph.links.end(), l) != graph.links.end())
            continue;
        store.touch(l, nullptr);
        if (l->end && l->end->owner)
            store.touch(l->end->owner, nullptr);
    }
    interp_.walk_delayed(graph);
}

// In the check mode, unless the frame already goes on in the driver.
void Executor::check_top() {
    if (frames_.back().body || frames_.back().next != StopPosition)
        check_(*frames_.back().instance);
}

template <bool Checked>
bool Executor::run(std::size_t base) {
    for (;;) {
        // Taken anew after every call and return: the frames may have moved,
        // and the continuation with them.
        if (frames_.back().body) {
            if (run_body<Checked>(base))
                return true;
            continue;
        }
        Frame& f = frames_.back();
        Instance& in = *f.instance;
        const Instr* const code = in.compiled->code.code.data();
        const Records& at = in.records;
        std::uint8_t* const reg = registers_.data();
        std::uint32_t pc = f.next;
        for (bool in_frame = true; in_frame;) {
            const Instr& i = code[pc++];
            switch (i.op) {
            case Op::Stop:
                return false;
            case Op::FlagTest:
                reg[i.r] = (at.behaviors[i.a]->flags & i.b) != 0;
                break;
            case Op::FlagSet:
                at.behaviors[i.a]->flags |= i.b;
                break;
            case Op::FlagClear:
                at.behaviors[i.a]->flags &= ~i.b;
                break;
            case Op::IoGet:
                reg[i.r] = (at.ios[i.a]->bits & of::IoActive) != 0;
                break;
            case Op::IoSet:
                at.ios[i.a]->bits |= of::IoActive;
                break;
            case Op::IoClear:
                at.ios[i.a]->bits &= ~of::IoActive;
                break;
            case Op::LinkSet:
                at.links[i.a]->old_flags |= i.b;
                break;
            case Op::LinkClear:
                at.links[i.a]->old_flags &= ~i.b;
                break;
            case Op::Queue:
                interp_.queue_link(*f.graph, *at.links[i.a]);
                break;
            case Op::Delayed:
                walk_generic(*f.graph);
                break;
            case Op::DelayedAny:
                reg[i.r] = !f.graph->delayed.empty();
                break;
            case Op::StackClear:
                f.graph->stack.clear();
                break;
            case Op::Push:
                f.graph->stack.push_back(at.behaviors[i.a]->id);
                break;
            case Op::Insert:
                interp_.insert_queued(*f.graph, at.behaviors[i.a]->id, static_cast<std::int32_t>(i.b));
                break;
            case Op::Pop: {
                // The limit is tested before the count, so at most limit + 1
                // pops.
                std::vector<BehaviorId>& stack = f.graph->stack;
                if (stack.empty()) {
                    pc = i.a;
                    break;
                }
                if (f.pops > f.limit) {
                    f.result = interp::block_result::InfiniteLoop;  // WarnInfiniteLoop prints a console line
                    pc = i.a;
                    break;
                }
                const std::vector<Procedure::Sub>& subs = f.procedure->subs;
                const auto sub = std::find_if(subs.begin(), subs.end(), [&at, top = stack.back()](const auto& s) {
                    return at.behaviors[s.behavior]->id == top;
                });
                if (sub == subs.end()) {
                    f.child = {};
                    return false;
                }
                ++f.pops;
                stack.pop_back();
                pc = sub->pos;
                break;
            }
            case Op::Branch:
                pc = i.a;
                break;
            case Op::BranchTrue:
            case Op::BranchFalse:
                if ((reg[i.r] != 0) == (i.op == Op::BranchTrue))
                    pc = i.a;
                break;
            // A call's return value is ignored (2.1).
            case Op::CallBlock:
                f.next = pc;
                f.child = at.behaviors[i.a]->id;
                if constexpr (Checked)
                    check_top();
                interp_.execute_block(*at.behaviors[i.a], *in.functions[i.a]);
                if constexpr (Checked)
                    check_top();
                in_frame = false;
                break;
            case Op::CallGraph: {
                state::BehaviorRecord& graph = *at.behaviors[i.a];
                f.next = pc;
                f.child = graph.id;
                if (!interp_.enter(graph))
                    break;  // too deep: it did nothing
                push(in, in.bodies[i.b], graph, true);
                in_frame = false;
                break;
            }
            case Op::Ret:
                if (base == 0)  // else an Execute around this one may go on in these graphs
                    generic_ends(in, *f.linked);
                result_ = f.result;
                late_.resize(f.late);
                frames_.pop_back();
                if (frames_.size() == base)
                    return true;
                interp_.leave();
                in_frame = false;
                break;
            }
        }
    }
}

template bool Executor::run<true>(std::size_t);
template bool Executor::run<false>(std::size_t);

}  // namespace reck2::lean
