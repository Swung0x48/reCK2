#include "reck2/lean/executor.hpp"

#include <algorithm>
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

Instance link(std::shared_ptr<const Compiled> compiled, Records records, interp::Interpreter& interp) {
    Instance in{std::move(compiled), std::move(records), {}};
    in.functions.resize(in.records.behaviors.size());
    for (const std::uint32_t b : in.compiled->code.blocks)
        in.functions[b] = interp.function_of(*in.records.behaviors[b]);
    return in;
}

void Executor::start(const Instance& instance, state::BehaviorRecord& graph) {
    push(instance, instance.compiled->code.procedures[0], graph);
}

void Executor::push(const Instance& instance, const Procedure& procedure, state::BehaviorRecord& graph) {
    registers_.resize(std::max<std::size_t>(registers_.size(), instance.compiled->code.registers));
    Frame f;
    f.instance = &instance;
    f.procedure = &procedure;
    f.graph = &graph;
    f.next = procedure.entry;
    f.limit = interp_.max_iterations();
    frames_.push_back(f);
    ++executes_;
}

// In the check mode, unless the frame already goes on in the driver.
void Executor::check_top() {
    if (frames_.back().next != StopPosition)
        checker_->check(*frames_.back().instance);
}

template <bool Check>
bool Executor::run(std::size_t base) {
    for (;;) {
        // Taken anew after every call and return: the frames may have moved,
        // and the continuation with them.
        Frame& f = frames_.back();
        const Instance& in = *f.instance;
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
                interp_.walk_delayed(*f.graph);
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
                if constexpr (Check)
                    check_top();
                interp_.execute_block(*at.behaviors[i.a], *in.functions[i.a]);
                if constexpr (Check)
                    check_top();
                in_frame = false;
                break;
            case Op::CallGraph: {
                state::BehaviorRecord& graph = *at.behaviors[i.a];
                f.next = pc;
                f.child = graph.id;
                if (!interp_.enter(graph))
                    break;  // too deep: it did nothing
                push(in, in.compiled->code.procedures[i.b], graph);
                in_frame = false;
                break;
            }
            case Op::Ret:
                result_ = f.result;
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
