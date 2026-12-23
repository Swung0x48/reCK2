#pragma once

// Instances and the executor (docs/spec/lean-code.md section 7).
//
// An Instance is compiled code linked to one graph of a host: what stands
// behind every number the code uses, and how to call each of its blocks.
//
// The executor runs linked code. It goes where a frame says to go on, to the
// end, and nothing else: it compiles nothing, asks no assumption whether it
// still holds, and reads no program entry. Where the code has nothing for a
// place it stops, and the driver (driver.hpp) goes on from there.
//
// It asks the Host (reader.hpp) for the instructions of section 4:
//
//   flags(b)  add_flags(b, bits)  drop_flags(b, bits)
//   active(io)  set_active(io, on)  mark(link, bits)  unmark(link, bits)
//   queue_link(graph, link)  walk_delayed(graph)  any_delayed(graph)
//   clear_stack(graph)  empty(graph)  on_top(graph, b)  pop(graph)
//   push(graph, b)  insert(graph, b, priority)
//   Block, block(b), call(Block, graph): Execute of a block out of `graph`
//   enter(graph)  leave(graph, parent, timing): what else an Execute of a
//       sub-graph begins and ends with; false: it is not to run
//   Timing, timing(): what the host notes when a graph Execute begins
//   limit()  loop_limit_hit(graph)
//   Id, id(b), find(Id): a name that outlives the behaviour; null when gone

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <utility>
#include <vector>

#include "reck2/lean/cache.hpp"
#include "reck2/lean/reader.hpp"

namespace reck2::lean {

// What an Execute gives (CK_BEHAVIOR_RETURN).
inline constexpr std::int32_t ResultOk = 0;
inline constexpr std::int32_t ResultInfiniteLoop = 8;

template <typename Host>
struct Instance {
    std::shared_ptr<const Compiled> compiled;
    Records<Host> records;                      // by the numbers of compiled->source
    std::vector<typename Host::Block> blocks;  // by behaviour number; of compiled->code.blocks
};

template <typename Host>
Instance<Host> link(Host& host, std::shared_ptr<const Compiled> compiled, Records<Host> records) {
    Instance<Host> in{std::move(compiled), std::move(records), {}};
    in.blocks.resize(in.records.behaviors.size());
    for (const std::uint32_t b : in.compiled->code.blocks)
        in.blocks[b] = host.block(*in.records.behaviors[b]);
    return in;
}

// One graph Execute in progress.
template <typename Host>
struct Frame {
    const Instance<Host>* instance = nullptr;
    const Procedure* procedure = nullptr;
    typename Host::Behavior* graph = nullptr;
    // The continuation: where to go on once the call in progress returns.
    std::uint32_t next = StopPosition;
    typename Host::Id child{};  // the behaviour that call runs; none at the loop head
    std::int32_t pops = 0;
    std::int32_t limit = 0;  // the loop limit when the Execute began (CK reads it once)
    std::int32_t result = ResultOk;
    typename Host::Timing timing{};
};

template <typename Host>
class Executor {
public:
    using Behavior = typename Host::Behavior;
    // Looks at an instance before and after each call (the check mode; driver.hpp).
    using Check = std::function<void(const Instance<Host>&)>;

    explicit Executor(Host& host) : host_(host) {}

    // The graph Executes in progress, a sub-graph's above its parent's.
    std::vector<Frame<Host>>& frames() { return frames_; }

    // Starts an Execute of `graph`, the instance's own graph.
    void start(const Instance<Host>& instance, Behavior& graph) {
        push(instance, instance.compiled->code.procedures[0], graph);
    }

    // Runs the top frame, and those below it down to number `base`, to their
    // end; gives true, and result() is what frame `base` returned. False: it
    // stopped in the top frame, which stands after the return of
    // Frame::child, or at its loop head when there is none.
    bool run(std::size_t base) { return check_ ? run<true>(base) : run<false>(base); }
    std::int32_t result() const { return result_; }

    std::uint64_t executes() const { return executes_; }  // Executes begun

    void set_check(Check check) { check_ = std::move(check); }

private:
    template <bool Checked>
    bool run(std::size_t base);

    void push(const Instance<Host>& instance, const Procedure& procedure, Behavior& graph) {
        registers_.resize(std::max<std::size_t>(registers_.size(), instance.compiled->code.registers));
        Frame<Host> f;
        f.instance = &instance;
        f.procedure = &procedure;
        f.graph = &graph;
        f.next = procedure.entry;
        f.limit = host_.limit();
        f.timing = host_.timing();
        frames_.push_back(f);
        ++executes_;
    }

    // In the check mode, unless the frame already goes on in the driver.
    void check_top() {
        if (frames_.back().next != StopPosition)
            check_(*frames_.back().instance);
    }

    Host& host_;
    std::vector<Frame<Host>> frames_;
    // No register is live across a call, so all frames share them.
    std::vector<std::uint8_t> registers_;
    std::int32_t result_ = ResultOk;
    std::uint64_t executes_ = 0;
    Check check_;
};

template <typename Host>
template <bool Checked>
bool Executor<Host>::run(std::size_t base) {
    for (;;) {
        // Taken anew after every call and return: the frames may have moved,
        // and the continuation with them.
        Frame<Host>& f = frames_.back();
        const Instance<Host>& in = *f.instance;
        const Instr* const code = in.compiled->code.code.data();
        const Records<Host>& at = in.records;
        std::uint8_t* const reg = registers_.data();
        Behavior& graph = *f.graph;
        std::uint32_t pc = f.next;
        for (bool in_frame = true; in_frame;) {
            const Instr& i = code[pc++];
            switch (i.op) {
            case Op::Stop:
                return false;
            case Op::FlagTest:
                reg[i.r] = (host_.flags(*at.behaviors[i.a]) & i.b) != 0;
                break;
            case Op::FlagSet:
                host_.add_flags(*at.behaviors[i.a], i.b);
                break;
            case Op::FlagClear:
                host_.drop_flags(*at.behaviors[i.a], i.b);
                break;
            case Op::IoGet:
                reg[i.r] = host_.active(*at.ios[i.a]);
                break;
            case Op::IoSet:
                host_.set_active(*at.ios[i.a], true);
                break;
            case Op::IoClear:
                host_.set_active(*at.ios[i.a], false);
                break;
            case Op::LinkSet:
                host_.mark(*at.links[i.a], i.b);
                break;
            case Op::LinkClear:
                host_.unmark(*at.links[i.a], i.b);
                break;
            case Op::Queue:
                host_.queue_link(graph, *at.links[i.a]);
                break;
            case Op::Delayed:
                host_.walk_delayed(graph);
                break;
            case Op::DelayedAny:
                reg[i.r] = host_.any_delayed(graph);
                break;
            case Op::StackClear:
                host_.clear_stack(graph);
                break;
            case Op::Push:
                host_.push(graph, *at.behaviors[i.a]);
                break;
            case Op::Insert:
                host_.insert(graph, *at.behaviors[i.a], static_cast<std::int32_t>(i.b));
                break;
            case Op::Pop: {
                // The limit is tested before the count, so at most limit + 1
                // pops.
                if (host_.empty(graph)) {
                    pc = i.a;
                    break;
                }
                if (f.pops > f.limit) {
                    host_.loop_limit_hit(graph);
                    f.result = ResultInfiniteLoop;
                    pc = i.a;
                    break;
                }
                const std::vector<Procedure::Sub>& subs = f.procedure->subs;
                const auto sub = std::find_if(subs.begin(), subs.end(), [&](const Procedure::Sub& s) {
                    return host_.on_top(graph, *at.behaviors[s.behavior]);
                });
                if (sub == subs.end()) {
                    f.child = {};
                    return false;
                }
                ++f.pops;
                host_.pop(graph);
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
            case Op::CallBlock: {
                const std::size_t depth = frames_.size();
                f.next = pc;
                f.child = host_.id(*at.behaviors[i.a]);
                if constexpr (Checked)
                    check_top();
                host_.call(in.blocks[i.a], graph);
                // An Execute inside it that broke off left its frames: CK2
                // catches an access violation in the block around it.
                frames_.resize(depth);
                if constexpr (Checked)
                    check_top();
                in_frame = false;
                break;
            }
            case Op::CallGraph: {
                Behavior& sub = *at.behaviors[i.a];
                f.next = pc;
                f.child = host_.id(sub);
                if (!host_.enter(sub))
                    break;  // it did nothing
                push(in, in.compiled->code.procedures[i.b], sub);
                in_frame = false;
                break;
            }
            case Op::Ret:
                result_ = f.result;
                if (frames_.size() > base + 1)
                    host_.leave(graph, *frames_[frames_.size() - 2].graph, f.timing);
                frames_.pop_back();
                if (frames_.size() == base)
                    return true;
                in_frame = false;
                break;
            }
        }
    }
}

}  // namespace reck2::lean
