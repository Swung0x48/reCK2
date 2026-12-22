#include "reck2/lean/runner.hpp"

#include <algorithm>
#include <cstddef>
#include <limits>
#include <memory>
#include <optional>
#include <variant>
#include <vector>

#include "path.hpp"
#include "reck2/interp/kernel.hpp"
#include "reck2/program/flags.hpp"
#include "reck2/state/store.hpp"

namespace reck2::lean {

using program::BehaviorId;
using Outcome = interp::GraphRun::Outcome;

// One procedure's path trees (section 12): each a first branch, the one
// taken last first.
struct Paths {
    std::vector<std::unique_ptr<Branch>> trees;
    std::uint32_t branches = 0;       // trees and continued branches (the budget)
    std::uint32_t branch_guards = 0;  // of the continued ones
};

// A unit and the paths of its procedures, which live and go with it.
struct Compiled {
    Unit unit;
    std::vector<Paths> paths;                     // per procedure
    const state::BehaviorRecord* root = nullptr;  // the root's record, which names the program entry; none once retired

    // Whether the root's program is still the one the unit was lowered from.
    bool current() const {
        return root && root->id == unit.root && root->entry->structure_version == unit.version;
    }
};

namespace {

const SubLabel* find_sub(const Unit& u, const Procedure& p, BehaviorId b) {
    for (const SubLabel& s : p.subs)
        if (u.behaviors[s.row].id == b)
            return &s;
    return nullptr;
}

// Calls f with every branch of a tree.
template <typename F>
void each_branch(const Branch& b, F&& f) {
    f(b);
    for (const PathExit& e : b.exits)
        if (e.next)
            each_branch(*e.next, f);
}

}  // namespace

Runner::Runner(interp::Interpreter& interp) : interp_(interp) {}
Runner::~Runner() = default;

interp::GraphRun Runner::run_graph(state::BehaviorRecord& graph) {
    const Place* found = place(graph.id);
    if (!found) {
        ++counts_.not_run;
        if (derive_)
            taken(false, std::nullopt);
        return {};
    }
    const Place at = *found;  // a root lowered in the execution may move the table
    ++counts_.runs;
    ++running_;
    if (derive_)
        taking_.emplace_back();  // a deque: nested Executes leave it in place
    const interp::GraphRun run = execute(*at.code, at.proc, graph, derive_ ? &taking_.back().ran : nullptr);
    if (derive_) {
        Taking t = std::move(taking_.back());
        taking_.pop_back();
        taken(at.proc == 0, t.on_path && t.ran.leaf ? std::optional<Ran>(std::move(t.ran)) : std::nullopt);
    }
    if (--running_ == 0 && !retired_.empty())
        retired_.clear();
    return run;
}

// The procedure of `graph` under its root's current unit; a root graph
// without one is lowered. nullptr: tier 0 does the graph.
const Runner::Place* Runner::place(BehaviorId graph) {
    const auto find = [this, graph]() -> const Place* {
        if (graph.index >= places_.size())
            return nullptr;
        const Place& p = places_[graph.index];
        return p.code && p.generation == graph.generation && p.code->current() ? &p : nullptr;
    };
    if (const Place* p = find())
        return p;
    if (interp_.module().root_of(graph) != graph)
        return nullptr;
    lower_root(graph);
    return find();
}

// A graph Execute ended, on paths throughout (`ran`) or not: its parent's, or
// the root's. One below a root that tier 0 is finishing belongs to neither.
void Runner::taken(bool root, std::optional<Ran> ran) {
    if (taking_.empty()) {
        ran_ = root ? std::move(ran) : std::nullopt;
    } else if (ran) {
        taking_.back().ran.subs.push_back(std::move(*ran));
    } else {
        taking_.back().on_path = false;
    }
}

void Runner::lower_root(BehaviorId root) {
    const state::BehaviorRecord* record = interp_.store().behavior(root);
    if (!record || record->entry->kind != program::BehaviorKind::Graph ||
        (record->entry->flags & program::behavior_flags::UseFunction) != 0 || interp_.module().root_of(root) != root)
        return;
    const std::uint32_t version = record->entry->structure_version;
    Lowered& l = units_[RootKey{root.index, root.generation}];
    if (l.state == Lowered::State::Current && l.version == version)
        return;
    if (l.state == Lowered::State::None)
        ++counts_.roots;
    else if (l.state == Lowered::State::Current)
        ++counts_.relowered;
    retire(l);
    l.state = Lowered::State::Current;
    l.version = version;
    std::variant<Unit, Refusal> lowered = lower(interp_.module(), interp_.values(), root);
    if (Unit* u = std::get_if<Unit>(&lowered)) {
        l.code = std::make_unique<Compiled>();
        l.code->unit = std::move(*u);
        l.code->root = record;
        const Unit& unit = l.code->unit;
        l.code->paths.resize(unit.procedures.size());
        for (std::uint32_t i = 0; i < unit.procedures.size(); ++i) {
            const BehaviorId graph = unit.behaviors[unit.procedures[i].graph].id;
            if (graph.index >= places_.size())
                places_.resize(graph.index + 1);
            places_[graph.index] = {l.code.get(), i, graph.generation};
        }
        ++counts_.lowered;
    } else if (const Refusal* r = std::get_if<Refusal>(&lowered)) {
        ++counts_.refused[static_cast<std::size_t>(*r)];
    }
}

// Takes the unit out of use. An activation of one of its procedures may be
// running still: it hands back after its call, and the unit goes when no
// activation is left (run_graph).
void Runner::retire(Lowered& l) {
    if (!l.code)
        return;
    for (Place& p : places_)
        if (p.code == l.code.get())
            p = {};
    l.code->root = nullptr;
    if (running_ > 0)
        retired_.push_back(std::move(l.code));
    l.code.reset();
}

void Runner::drop_units(std::span<const program::Ref> entries) {
    std::vector<std::uint32_t> numbers;
    for (const program::Ref e : entries)
        numbers.push_back(e.index);
    std::sort(numbers.begin(), numbers.end());
    const auto named = [&numbers](std::uint32_t index) {
        return std::binary_search(numbers.begin(), numbers.end(), index);
    };
    // A delayed link's end has no row, but closed() and the path builder read
    // it: a link row also stands for its end.
    const program::Module& m = interp_.module();
    const auto link_named = [&](const LinkRow& r) {
        const program::Link* l = m.link(r.id);
        return named(r.id.index) || (l && named(l->end.index));
    };
    const auto has_row = [&](const Unit& u) {
        return std::any_of(u.behaviors.begin(), u.behaviors.end(), [&](const BehaviorRow& r) { return named(r.id.index); }) ||
               std::any_of(u.ios.begin(), u.ios.end(), [&](const IoRow& r) { return named(r.id.index); }) ||
               std::any_of(u.links.begin(), u.links.end(), link_named);
    };
    for (auto& [key, l] : units_)
        if (l.state == Lowered::State::Current && (named(key.first) || (l.code && has_row(l.code->unit))))
            forget(l);
}

void Runner::drop_units() {
    for (auto& [key, l] : units_)
        if (l.state == Lowered::State::Current)
            forget(l);
}

void Runner::forget(Lowered& l) {
    l.state = Lowered::State::Dropped;
    retire(l);
    ++counts_.dropped;
}

std::vector<GraphPaths> Runner::paths() const {
    std::vector<GraphPaths> out;
    for (const auto& [key, l] : units_) {
        if (!l.code)
            continue;
        const Unit& u = l.code->unit;
        for (std::size_t i = 0; i < u.procedures.size(); ++i)
            if (const Paths& p = l.code->paths[i]; !p.trees.empty())
                out.push_back({u.root, u.behaviors[u.procedures[i].graph].id, static_cast<std::uint32_t>(p.trees.size()),
                               p.branches, p.branch_guards});
    }
    return out;
}

std::pair<std::uint64_t, std::uint64_t> Runner::forced_exits() const {
    std::pair<std::uint64_t, std::uint64_t> n{0, 0};
    const auto count = [&n](const Branch& b) {
        for (const PathExit& e : b.exits) {
            n.first += e.forced ? 1 : 0;
            n.second += e.kind == ExitKind::Unseen ? 1 : 0;
        }
    };
    for (const auto& [key, l] : units_)
        if (l.code)
            for (const Paths& p : l.code->paths)
                for (const std::unique_ptr<Branch>& t : p.trees)
                    each_branch(*t, count);
    return n;
}

// A graph Execute on tier 1 (section 12): a closed graph's trees, the one
// taken last first, the first whose entry guards hold; else the generic code,
// building a tree beside it while the budget lasts. Any tree that takes an
// entry state is correct; the order only makes a repeated entry state find its
// tree first, and depends on nothing but the executions.
interp::GraphRun Runner::execute(Compiled& c, std::uint32_t proc, state::BehaviorRecord& graph, Ran* ran) {
    const Procedure& p = c.unit.procedures[proc];
    if (!p.closed) {
        ++counts_.not_closed;
        return generic(c, proc, graph, p.scan, 0, nullptr, nullptr);
    }
    std::vector<std::unique_ptr<Branch>>& trees = c.paths[proc].trees;
    for (std::size_t i = 0; i < trees.size(); ++i) {
        Branch& tree = *trees[i];
        if (!enters(tree, graph)) {
            if (ran)
                ran->missed += tree.guard_count;
            continue;
        }
        if (i > 0)
            std::rotate(trees.begin(), trees.begin() + static_cast<std::ptrdiff_t>(i),
                        trees.begin() + static_cast<std::ptrdiff_t>(i) + 1);
        return on_tree(c, proc, graph, tree, ran);
    }
    ++counts_.no_tree;
    std::optional<Builder> b;
    if (c.paths[proc].branches < BranchBudget)
        b.emplace(interp_, c.unit, p, derive_);
    else
        ++counts_.over_budget;
    return generic(c, proc, graph, p.scan, 0, b ? &*b : nullptr, nullptr);
}

// Whether a branch's guards hold (section 12).
bool Runner::enters(const Branch& b, const state::BehaviorState& graph) const {
    return holds(b.guards, graph) && b.limit <= interp_.max_iterations();
}

// Runs a tree whose entry guards hold. A nested Execute of the same graph may
// add a branch at an exit; those already there stay where they are.
interp::GraphRun Runner::on_tree(Compiled& c, std::uint32_t proc, state::BehaviorRecord& graph, Branch& tree, Ran* ran) {
    interp::SchedulerSteps steps(interp_);
    std::uint64_t pick = std::numeric_limits<std::uint64_t>::max();  // the test a forced exit leaves at
    if (force_exits_ && tree.tests > 0)
        pick = tree.runs % tree.tests;
    ++tree.runs;
    Branch* b = &tree;
    for (std::size_t i = 0, tests = 0;; ++i) {
        const Step& s = b->code[i];
        switch (s.op) {
        case Step::Op::Put:
            put(b->recipes[s.a], graph);
            break;
        case Step::Op::Call:
            // The return value is ignored (ck-scheduling.md 2.1).
            steps.execute(*s.callee);
            if (!c.current()) {
                // Entries may be gone, their records given to new ones: by handle.
                const HandBack& h = b->hand_backs[s.a];
                put(interp_, h.recipe);
                ++counts_.hand_backs;
                return {Outcome::HandBack, interp::block_result::Ok, h.pops, h.callee};
            }
            break;
        case Step::Op::Test: {
            const bool forced = tests++ == pick;
            if (!forced && ((*s.word.at & s.word.mask) != 0) == (s.word.value != 0))
                break;
            PathExit& e = b->exits[s.a];
            if (!forced && e.next && enters(*e.next, graph)) {
                b = e.next.get();
                i = std::numeric_limits<std::size_t>::max();  // its first step is next
                break;
            }
            e.forced = e.forced || forced;
            return leave(c, proc, graph, tree, e, forced ? ExitKind::Forced : e.next ? ExitKind::Guard : ExitKind::Unseen);
        }
        case Step::Op::Stop:
            return leave(c, proc, graph, tree, b->exits[s.a], ExitKind::Stop);
        case Step::Op::Ret:
            ++counts_.on_path;
            if (ran)
                ran->leaf = b->leaf;
            return {Outcome::Done, interp::block_result::Ok, 0, {}};
        }
    }
}

// Leaves a tree at exit `e`, the store made whole by its recipe. Before an
// opaque call tier 0 stands at the same place, its loop's head, and goes on
// from there; a forced run checks the generic code instead. Elsewhere the
// generic code goes on, building a branch at an exit whose test saw a result
// no branch has.
interp::GraphRun Runner::leave(Compiled& c, std::uint32_t proc, state::BehaviorRecord& graph, Branch& tree, PathExit& e,
                               ExitKind how) {
    ++counts_.exits[static_cast<std::size_t>(how)];
    put(e.recipe, graph);
    if (how == ExitKind::Stop && !force_exits_)
        return {Outcome::HandBack, interp::block_result::Ok, e.pops, {}};
    std::optional<Builder> b;
    if (how == ExitKind::Unseen && c.paths[proc].branches < BranchBudget)
        b.emplace(interp_, c.unit, c.unit.procedures[proc], derive_, e);
    return generic(c, proc, graph, e.pc, e.pops, b ? &*b : nullptr, &tree, &e);
}

// The generic code from `pc` to the end, with a builder following it: what it
// built becomes a new tree, or the branch at exit `e` of `tree`.
interp::GraphRun Runner::generic(Compiled& c, std::uint32_t proc, state::BehaviorRecord& graph, std::uint32_t pc,
                                 std::int32_t pops, Builder* b, Branch* tree, PathExit* e) {
    const interp::GraphRun run = this->run(c, c.unit.procedures[proc], graph, pc, pops, b);
    if (run.outcome == Outcome::HandBack)
        ++counts_.hand_backs;
    if (!b)
        return run;
    Paths& paths = c.paths[proc];
    if (b->state() != Builder::State::Done) {
        ++counts_.given_up;
    } else if (!e) {
        paths.trees.insert(paths.trees.begin(), b->take());
        ++paths.branches;
        ++counts_.trees;
    } else if (!e->next) {  // a nested Execute may have continued it first
        e->next = b->take();
        tree->tests = std::max(tree->tests, e->next->tests);
        ++paths.branches;
        paths.branch_guards += e->next->guard_count;
        ++counts_.continued;
        counts_.branch_guards += e->next->guard_count;
    }
    return run;
}

// The instructions (docs/spec/lean-code.md section 4) on the state store,
// through the steps tier 0 uses. Registers and the pop count belong to the
// activation, so a nested Execute of the same graph has its own.
interp::GraphRun Runner::run(const Compiled& c, const Procedure& p, state::BehaviorRecord& graph, std::uint32_t pc,
                             std::int32_t pops, Builder* b) {
    interp::SchedulerSteps steps(interp_);
    state::Store& store = interp_.store();
    const Unit& u = c.unit;
    std::vector<std::uint8_t> reg(p.registers, 0);
    std::int32_t result = interp::block_result::Ok;
    for (;;) {
        const Instr& in = u.code[pc];
        if (b)
            b->step(pc, in, pops);
        ++pc;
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
            steps.queue_link(graph, u.links[in.a].id);
            break;
        case Op::Delayed:
            steps.walk_delayed(graph);
            break;
        case Op::DelayedAny:
            reg[in.r] = !graph.delayed.empty();
            break;
        case Op::StackClear:
            graph.stack.clear();
            break;
        case Op::Push:
            graph.stack.push_back(u.behaviors[in.a].id);
            break;
        case Op::Insert:
            steps.insert(graph, u.behaviors[in.a].id, u.behaviors[in.a].priority);
            break;
        case Op::Pop: {
            // The loop head of CKBehavior::Execute (2.1, 2.4): the limit is
            // tested before the count, so at most max + 1 pops. An entry
            // this procedure has no code for goes back to tier 0 unpopped.
            std::vector<BehaviorId>& stack = graph.stack;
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
        case Op::BranchFalse:
            if ((reg[in.r] != 0) == (in.op == Op::BranchTrue))
                pc = in.a;
            break;
        case Op::Call:
            // The return value is ignored (2.1). When the call changed the
            // root's program, tier 0 finishes from here: the store holds all
            // of tier 0's state but the pop count and the behaviour just run.
            interp_.execute(u.behaviors[in.a].id);
            if (!c.current())
                return {Outcome::HandBack, interp::block_result::Ok, pops, u.behaviors[in.a].id};
            break;
        case Op::Ret:
            return {Outcome::Done, result, pops, {}};
        }
    }
}

}  // namespace reck2::lean
