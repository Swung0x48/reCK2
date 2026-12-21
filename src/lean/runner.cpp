#include "reck2/lean/runner.hpp"

#include <cstddef>
#include <variant>
#include <vector>

#include "reck2/interp/kernel.hpp"
#include "reck2/state/store.hpp"

namespace reck2::lean {

using program::BehaviorId;
using Outcome = interp::GraphRun::Outcome;

namespace {

const Procedure* find_procedure(const Unit& u, BehaviorId graph) {
    for (const Procedure& p : u.procedures)
        if (u.behaviors[p.graph].id == graph)
            return &p;
    return nullptr;
}

const SubLabel* find_sub(const Unit& u, const Procedure& p, BehaviorId b) {
    for (const SubLabel& s : p.subs)
        if (u.behaviors[s.row].id == b)
            return &s;
    return nullptr;
}

}  // namespace

interp::GraphRun Runner::run_graph(BehaviorId graph) {
    const BehaviorId root = interp_.module().root_of(graph);
    const std::shared_ptr<const Unit> unit = root == graph ? unit_for_root(root) : current_unit(root);
    const Procedure* p = unit ? find_procedure(*unit, graph) : nullptr;
    if (!p) {
        ++counts_.not_run;
        return {};
    }
    ++counts_.runs;
    const interp::GraphRun run = execute(*unit, *p);
    if (run.outcome == Outcome::HandBack)
        ++counts_.hand_backs;
    return run;
}

std::shared_ptr<const Unit> Runner::unit_for_root(BehaviorId root) {
    const RootKey key{root.index, root.generation};
    const std::uint32_t version = interp_.module().behavior(root)->structure_version;
    const auto it = units_.find(key);
    if (it == units_.end())
        ++counts_.roots;
    else if (!it->second.dropped && it->second.version == version)
        return it->second.unit;
    else if (!it->second.dropped)
        ++counts_.relowered;
    std::variant<Unit, Refusal> lowered = lower(interp_.module(), root);
    std::shared_ptr<const Unit> unit;
    if (Unit* u = std::get_if<Unit>(&lowered)) {
        unit = std::make_shared<const Unit>(std::move(*u));
        ++counts_.lowered;
    } else if (const Refusal* r = std::get_if<Refusal>(&lowered)) {
        ++counts_.refused[static_cast<std::size_t>(*r)];
    }
    units_.insert_or_assign(key, Lowered{version, unit});
    return unit;
}

void Runner::drop_units() {
    for (auto& [key, l] : units_) {
        if (l.dropped)
            continue;
        l.dropped = true;
        l.unit.reset();
        ++counts_.dropped;
    }
}

std::shared_ptr<const Unit> Runner::current_unit(BehaviorId root) const {
    const auto it = units_.find(RootKey{root.index, root.generation});
    if (it == units_.end() || !it->second.unit || !current(*it->second.unit))
        return nullptr;
    return it->second.unit;
}

bool Runner::current(const Unit& u) const {
    const program::Behavior* root = interp_.module().behavior(u.root);
    return root && root->structure_version == u.version;
}

// The instructions (docs/spec/lean-code.md section 4) on the state store,
// through the steps tier 0 uses. Registers and the pop count belong to this
// activation, so a nested Execute of the same graph has its own.
interp::GraphRun Runner::execute(const Unit& u, const Procedure& p) {
    interp::SchedulerSteps steps(interp_);
    state::Store& store = interp_.store();
    const BehaviorId graph = u.behaviors[p.graph].id;
    std::vector<std::uint8_t> reg(p.registers, 0);
    std::int32_t pops = 0;
    std::int32_t result = interp::block_result::Ok;
    std::uint32_t pc = p.scan;
    for (;;) {
        const Instr& in = u.code[pc++];
        switch (in.op) {
        case Op::FlagTest:
            reg[in.r] = (steps.flags(u.behaviors[in.a].id) & in.b) != 0;
            break;
        case Op::FlagSet:
            steps.modify_flags(u.behaviors[in.a].id, in.b, 0);
            break;
        case Op::FlagClear:
            steps.modify_flags(u.behaviors[in.a].id, 0, in.b);
            break;
        case Op::IoGet:
            reg[in.r] = steps.io_active(u.ios[in.a].id);
            break;
        case Op::IoSet:
            steps.set_io_active(u.ios[in.a].id, true);
            break;
        case Op::IoClear:
            steps.set_io_active(u.ios[in.a].id, false);
            break;
        case Op::LinkSet:
            if (state::LinkState* ls = store.link(u.links[in.a].id))
                ls->old_flags |= in.b;
            break;
        case Op::LinkClear:
            if (state::LinkState* ls = store.link(u.links[in.a].id))
                ls->old_flags &= ~in.b;
            break;
        case Op::Queue:
            steps.queue_link(graph, u.links[in.a].id, u.links[in.a].initial_delay);
            break;
        case Op::Delayed:
            steps.walk_delayed(graph);
            break;
        case Op::DelayedAny:
            reg[in.r] = !store.behavior(graph)->delayed.empty();
            break;
        case Op::StackClear:
            store.behavior(graph)->stack.clear();
            break;
        case Op::Push:
            store.behavior(graph)->stack.push_back(u.behaviors[in.a].id);
            break;
        case Op::Insert:
            steps.insert(graph, u.behaviors[in.a].id, u.behaviors[in.a].priority);
            break;
        case Op::Pop: {
            // The loop head of CKBehavior::Execute (2.1, 2.4): the limit is
            // tested before the count, so at most max + 1 pops. An entry
            // this procedure has no code for goes back to tier 0 unpopped.
            std::vector<BehaviorId>& stack = store.behavior(graph)->stack;
            if (stack.empty()) {
                pc = in.a;
                break;
            }
            if (pops > interp_.max_iterations()) {
                result = interp::block_result::InfiniteLoop;
                pc = in.a;
                break;
            }
            const SubLabel* sub = find_sub(u, p, stack.back());
            if (!sub)
                return {Outcome::HandBack, interp::block_result::Ok, pops, {}};
            ++pops;
            stack.pop_back();
            pc = sub->pos;
            break;
        }
        case Op::Branch:
            pc = in.a;
            break;
        case Op::BranchTrue:
            if (reg[in.r])
                pc = in.a;
            break;
        case Op::BranchFalse:
            if (!reg[in.r])
                pc = in.a;
            break;
        case Op::Call:
            // The return value is ignored (2.1). When the call changed the
            // root's program, tier 0 finishes from here: the store holds all
            // of tier 0's state but the pop count and the behaviour just run.
            interp_.execute(u.behaviors[in.a].id);
            if (!current(u))
                return {Outcome::HandBack, interp::block_result::Ok, pops, u.behaviors[in.a].id};
            break;
        case Op::Ret:
            return {Outcome::Done, result, pops, {}};
        }
    }
}

}  // namespace reck2::lean
