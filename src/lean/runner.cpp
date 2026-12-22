#include "reck2/lean/runner.hpp"

#include <algorithm>
#include <cstddef>
#include <deque>
#include <limits>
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

// A unit and the path trees of its procedures (section 12), which live and
// go with it.
struct Compiled {
    Unit unit;
    std::vector<std::deque<Tree>> trees;          // per procedure; a deque, so a tree stays put while others are added
    std::vector<std::vector<std::uint32_t>> order;  // per procedure: its trees, the one taken last first
    std::vector<std::uint32_t> branches;          // per procedure: trees and continued branches (the budget)
    std::vector<std::uint32_t> branch_guards;     // per procedure

    explicit Compiled(Unit u)
        : unit(std::move(u)),
          trees(unit.procedures.size()),
          order(unit.procedures.size()),
          branches(unit.procedures.size()),
          branch_guards(unit.procedures.size()) {}
};

// One activation of a procedure: its registers and pops, and in a tree the
// exit a failing guard leaves through and the forced-exit turn.
struct Runner::Frame {
    static constexpr std::uint32_t Entry = std::numeric_limits<std::uint32_t>::max();
    std::vector<std::uint8_t> reg;
    std::int32_t pops = 0;
    std::int32_t result = interp::block_result::Ok;
    std::uint32_t fail = Entry;  // Entry: a failing guard means the tree does not take the entry state
    std::uint32_t tests = 0;     // tests passed in this run of a tree
    std::uint64_t pick = std::numeric_limits<std::uint64_t>::max();  // the test a forced exit leaves at
};

// Why run() stopped.
struct Runner::Stop {
    enum class Kind : std::uint8_t { Ret, HandBack, Exit, Miss };
    Kind kind = Kind::Ret;
    std::uint32_t exit = 0;  // Exit: the tree's exit; Ret in a tree: its leaf; Miss: the guards read
    ExitKind how = ExitKind::Stop;
    BehaviorId last;  // HandBack: the behaviour just run, if any
};

namespace {

std::size_t find_procedure(const Unit& u, BehaviorId graph) {
    for (std::size_t i = 0; i < u.procedures.size(); ++i)
        if (u.behaviors[u.procedures[i].graph].id == graph)
            return i;
    return u.procedures.size();
}

const SubLabel* find_sub(const Unit& u, const Procedure& p, BehaviorId b) {
    for (const SubLabel& s : p.subs)
        if (u.behaviors[s.row].id == b)
            return &s;
    return nullptr;
}

// The exit a test's branch in a tree leads to: its exit instruction, or the
// continued branch whose first instruction names it.
std::uint32_t exit_of(const std::vector<Instr>& code, std::uint32_t target) {
    const Instr& in = code[target];
    return in.op == Op::Exit ? in.a : code[in.a].a;
}

}  // namespace

Runner::~Runner() = default;

interp::GraphRun Runner::run_graph(BehaviorId graph) {
    const BehaviorId root = interp_.module().root_of(graph);
    const std::shared_ptr<Compiled> code = root == graph ? unit_for_root(root) : current_unit(root);
    const std::size_t proc = code ? find_procedure(code->unit, graph) : 0;
    if (!code || proc == code->unit.procedures.size()) {
        ++counts_.not_run;
        if (derive_)
            taken(std::nullopt);
        return {};
    }
    ++counts_.runs;
    if (derive_)
        taking_.emplace_back();  // a deque: nested Executes leave it in place
    const interp::GraphRun run = execute(*code, proc, derive_ ? &taking_.back().ran : nullptr);
    if (run.outcome == Outcome::HandBack)
        ++counts_.hand_backs;
    if (derive_) {
        Taking t = std::move(taking_.back());
        taking_.pop_back();
        taken(t.on_path && t.ran.leaf ? std::optional<Ran>(std::move(t.ran)) : std::nullopt);
    }
    return run;
}

// A graph Execute ended, on paths throughout (`ran`) or not: its parent's,
// or the outermost one's.
void Runner::taken(std::optional<Ran> ran) {
    if (taking_.empty()) {
        ran_ = std::move(ran);
    } else if (ran) {
        taking_.back().ran.subs.push_back(std::move(*ran));
    } else {
        taking_.back().on_path = false;
    }
}

void Runner::lower_root(BehaviorId root) {
    const program::Behavior* b = interp_.module().behavior(root);
    if (b && b->kind == program::BehaviorKind::Graph && (b->flags & program::behavior_flags::UseFunction) == 0 &&
        interp_.module().root_of(root) == root)
        unit_for_root(root);
}

std::shared_ptr<Compiled> Runner::unit_for_root(BehaviorId root) {
    const RootKey key{root.index, root.generation};
    const std::uint32_t version = interp_.module().behavior(root)->structure_version;
    const auto it = units_.find(key);
    if (it == units_.end())
        ++counts_.roots;
    else if (!it->second.dropped && it->second.version == version)
        return it->second.code;
    else if (!it->second.dropped)
        ++counts_.relowered;
    std::variant<Unit, Refusal> lowered = lower(interp_.module(), interp_.values(), root);
    std::shared_ptr<Compiled> code;
    if (Unit* u = std::get_if<Unit>(&lowered)) {
        code = std::make_shared<Compiled>(std::move(*u));
        ++counts_.lowered;
    } else if (const Refusal* r = std::get_if<Refusal>(&lowered)) {
        ++counts_.refused[static_cast<std::size_t>(*r)];
    }
    units_.insert_or_assign(key, Lowered{version, code});
    return code;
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
        if (!l.dropped && (named(key.first) || (l.code && has_row(l.code->unit))))
            forget(l);
}

void Runner::drop_units() {
    for (auto& [key, l] : units_)
        if (!l.dropped)
            forget(l);
}

void Runner::forget(Lowered& l) {
    l.dropped = true;
    l.code.reset();
    ++counts_.dropped;
}

std::shared_ptr<Compiled> Runner::current_unit(BehaviorId root) const {
    const auto it = units_.find(RootKey{root.index, root.generation});
    if (it == units_.end() || !it->second.code || !current(it->second.code->unit))
        return nullptr;
    return it->second.code;
}

bool Runner::current(const Unit& u) const {
    const program::Behavior* root = interp_.module().behavior(u.root);
    return root && root->structure_version == u.version;
}

std::vector<GraphPaths> Runner::paths() const {
    std::vector<GraphPaths> out;
    for (const auto& [key, l] : units_) {
        if (!l.code)
            continue;
        const Compiled& c = *l.code;
        for (std::size_t i = 0; i < c.trees.size(); ++i)
            if (!c.trees[i].empty())
                out.push_back({c.unit.root, c.unit.behaviors[c.unit.procedures[i].graph].id,
                               static_cast<std::uint32_t>(c.trees[i].size()), c.branches[i], c.branch_guards[i]});
    }
    return out;
}

std::pair<std::uint64_t, std::uint64_t> Runner::forced_exits() const {
    std::pair<std::uint64_t, std::uint64_t> n{0, 0};
    for (const auto& [key, l] : units_)
        for (std::size_t i = 0; l.code && i < l.code->trees.size(); ++i)
            for (const Tree& t : l.code->trees[i])
                for (const PathExit& e : t.exits) {
                    n.first += e.forced ? 1 : 0;
                    n.second += e.kind == ExitKind::Unseen ? 1 : 0;
                }
    return n;
}

// A graph Execute on tier 1 (section 12): a closed graph's trees, the one
// taken last first, the first whose entry guards hold; else the generic code,
// building a tree beside it while the budget lasts. An exit hands the rest to
// the generic code, building a branch there when the exit's test saw a result
// no branch has. Any tree that takes an entry state is correct; the order only
// makes a repeated entry state find its tree first, and depends on nothing but
// the executions.
interp::GraphRun Runner::execute(Compiled& c, std::size_t proc, Ran* ran) {
    const Unit& u = c.unit;
    const Procedure& p = u.procedures[proc];
    Frame f;
    f.reg.assign(p.registers, 0);
    if (!p.closed) {
        ++counts_.not_closed;
        return generic(c, proc, p.scan, f, nullptr, nullptr, 0);
    }
    std::vector<std::uint32_t>& order = c.order[proc];
    // A miss writes nothing and calls nothing, so the order holds still
    // until a tree takes the entry state.
    for (std::size_t i = 0; i < order.size(); ++i) {
        const std::uint32_t k = order[i];
        Tree& t = c.trees[proc][k];
        f.pick = force_exits_ && t.tests > 0 ? t.runs % t.tests : std::numeric_limits<std::uint64_t>::max();
        const Stop s = run(u, p, t.code, 0, f, nullptr, &t);
        if (s.kind == Stop::Kind::Miss) {
            if (ran)
                ran->missed += s.exit;
            continue;
        }
        ++t.runs;
        // To the front; a nested Execute may have reordered meanwhile.
        const auto at = std::find(order.begin(), order.end(), k);
        std::rotate(order.begin(), at, at + 1);
        if (s.kind == Stop::Kind::Ret) {
            ++counts_.on_path;
            if (ran)
                ran->leaf = t.leaves[s.exit];
            return {Outcome::Done, f.result, f.pops, {}};
        }
        if (s.kind == Stop::Kind::HandBack)
            return {Outcome::HandBack, interp::block_result::Ok, f.pops, s.last};
        ++counts_.exits[static_cast<std::size_t>(s.how)];
        const PathExit e = t.exits[s.exit];  // a copy: a nested Execute may add exits
        put(interp_, t.recipes[e.recipe]);   // the generic code reads the store whole
        std::optional<Builder> b;
        if (s.how == ExitKind::Unseen && !e.continued && c.branches[proc] < BranchBudget)
            b.emplace(interp_, u, p, s.exit, e);
        f.pops = e.pops;
        return generic(c, proc, e.pc, f, b ? &*b : nullptr, &t, s.exit);
    }
    ++counts_.no_tree;
    std::optional<Builder> b;
    if (c.branches[proc] < BranchBudget)
        b.emplace(interp_, u, p);
    else
        ++counts_.over_budget;
    return generic(c, proc, p.scan, f, b ? &*b : nullptr, nullptr, 0);
}

// The generic code from `pc` to the end, with a builder following it: what it
// built becomes a new tree, or (`t`) the branch at exit `exit` of tree t.
interp::GraphRun Runner::generic(Compiled& c, std::size_t proc, std::uint32_t pc, Frame& f, Builder* b, Tree* t,
                                 std::uint32_t exit) {
    const Stop s = run(c.unit, c.unit.procedures[proc], c.unit.code, pc, f, b, nullptr);
    if (b && b->state() != Builder::State::Done) {
        ++counts_.given_up;
    } else if (b && !t) {
        Branch br = b->take();
        c.order[proc].insert(c.order[proc].begin(), static_cast<std::uint32_t>(c.trees[proc].size()));
        Tree& nt = c.trees[proc].emplace_back();
        nt.code = std::move(br.code);
        nt.lists = std::move(br.lists);
        nt.recipes = std::move(br.recipes);
        nt.exits = std::move(br.exits);
        nt.tests = br.tests;
        if (br.leaf)
            nt.leaves.push_back(std::move(br.leaf));  // its ret names leaf 0
        ++c.branches[proc];
        ++counts_.trees;
    } else if (b && !t->exits[exit].continued) {  // a nested Execute may have continued it first
        Branch br = b->take();
        const std::uint32_t base = static_cast<std::uint32_t>(t->code.size());
        const std::uint32_t exits = static_cast<std::uint32_t>(t->exits.size());
        const std::uint32_t lists = static_cast<std::uint32_t>(t->lists.size());
        const std::uint32_t recipes = static_cast<std::uint32_t>(t->recipes.size());
        for (Instr in : br.code) {
            if (in.op == Op::BranchTrue || in.op == Op::BranchFalse)
                in.a += base;
            else if (in.op == Op::Exit)
                in.a += exits;
            else if (in.op == Op::GuardList)
                in.a += lists;
            else if (in.op == Op::Put)
                in.a += recipes;
            else if (in.op == Op::Call)
                in.b += recipes;
            else if (in.op == Op::Ret)
                in.a = static_cast<std::uint32_t>(t->leaves.size());
            t->code.push_back(in);
        }
        if (br.leaf)
            t->leaves.push_back(std::move(br.leaf));
        for (PathExit& e : br.exits) {
            e.pos += base;
            e.recipe += recipes;
            t->exits.push_back(std::move(e));
        }
        for (std::vector<program::LinkId>& l : br.lists)
            t->lists.push_back(std::move(l));
        for (Recipe& r : br.recipes)
            t->recipes.push_back(std::move(r));
        t->code[t->exits[exit].pos] = {Op::Branch, 0, base, 0};
        t->exits[exit].continued = true;
        t->tests = std::max(t->tests, br.tests);
        ++c.branches[proc];
        c.branch_guards[proc] += br.guards;
        ++counts_.continued;
        counts_.branch_guards += br.guards;
    }
    if (s.kind == Stop::Kind::HandBack)
        return {Outcome::HandBack, interp::block_result::Ok, f.pops, s.last};
    return {Outcome::Done, f.result, f.pops, {}};
}

// The instructions (docs/spec/lean-code.md sections 4 and 12) on the state
// store, through the steps tier 0 uses: the unit's code, or a tree's (`t`).
// Registers and the pop count belong to the activation, so a nested Execute
// of the same graph has its own. Instructions are copied out and code is
// indexed afresh at every step: a nested Execute may add to a tree.
Runner::Stop Runner::run(const Unit& u, const Procedure& p, const std::vector<Instr>& code, std::uint32_t pc,
                         Frame& f, Builder* b, Tree* t) {
    interp::SchedulerSteps steps(interp_);
    state::Store& store = interp_.store();
    const BehaviorId graph = u.behaviors[p.graph].id;
    // A guard that does not hold: at a tree's entry the tree does not take
    // the entry state; at a branch point the execution leaves there.
    const auto failed = [&f, &pc]() -> Stop {
        if (f.fail == Frame::Entry)
            return {Stop::Kind::Miss, pc, ExitKind::Stop, {}};  // a tree's entry guards come first
        return {Stop::Kind::Exit, f.fail, ExitKind::Guard, {}};
    };
    for (;;) {
        const Instr in = code[pc];
        if (b)
            b->step(pc, in, f.pops);
        ++pc;
        switch (in.op) {
        case Op::FlagTest:
            f.reg[in.r] = (steps.flags(u.behaviors[in.a].id) & in.b) != 0;
            break;
        case Op::FlagSet:
            steps.modify_flags(u.behaviors[in.a].id, in.b, 0);
            break;
        case Op::FlagClear:
            steps.modify_flags(u.behaviors[in.a].id, 0, in.b);
            break;
        case Op::IoGet:
            f.reg[in.r] = steps.io_active(u.ios[in.a].id);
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
            f.reg[in.r] = !store.behavior(graph)->delayed.empty();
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
            if (f.pops > interp_.max_iterations()) {
                f.result = interp::block_result::InfiniteLoop;
                pc = in.a;
                break;
            }
            const SubLabel* sub = find_sub(u, p, stack.back());
            if (!sub)
                return {Stop::Kind::HandBack, 0, ExitKind::Stop, {}};
            ++f.pops;
            stack.pop_back();
            pc = sub->pos;
            break;
        }
        case Op::Branch:
            pc = in.a;
            break;
        case Op::BranchTrue:
        case Op::BranchFalse:
            // In a tree every conditional branch is a test (section 12).
            if (t && f.tests++ == f.pick) {
                const std::uint32_t k = exit_of(code, in.a);
                t->exits[k].forced = true;
                return {Stop::Kind::Exit, k, ExitKind::Forced, {}};
            }
            if ((f.reg[in.r] != 0) == (in.op == Op::BranchTrue))
                pc = in.a;
            break;
        case Op::Call:
            // The return value is ignored (2.1). When the call changed the
            // root's program, tier 0 finishes from here: the store holds all
            // of tier 0's state but the pop count and the behaviour just run,
            // once a tree has written what it held back (section 14).
            interp_.execute(u.behaviors[in.a].id);
            if (!current(u)) {
                if (t)
                    put(interp_, t->recipes[in.b]);
                return {Stop::Kind::HandBack, 0, ExitKind::Stop, u.behaviors[in.a].id};
            }
            break;
        case Op::Ret:
            return {Stop::Kind::Ret, in.a, ExitKind::Stop, {}};
        case Op::GuardFlags:
            if ((steps.flags(u.behaviors[in.a].id) & in.b) != in.r)
                return failed();
            break;
        case Op::GuardIo:
            if (steps.io_active(u.ios[in.a].id) != (in.r != 0))
                return failed();
            break;
        case Op::GuardLink: {
            const state::LinkState* ls = store.link(u.links[in.a].id);
            if (!ls || delay_state(*ls) != in.r)
                return failed();
            break;
        }
        case Op::GuardList:
            if (store.behavior(graph)->delayed != t->lists[in.a])
                return failed();
            break;
        case Op::GuardLimit:
            if (interp_.max_iterations() < static_cast<std::int32_t>(in.r))
                return failed();
            break;
        case Op::OnFail:
            f.fail = in.a;
            break;
        case Op::StackPop:  // the stack is written by the recipes
            ++f.pops;
            break;
        case Op::Exit:
            return {Stop::Kind::Exit, in.a, t->exits[in.a].kind, {}};
        case Op::Put:
            put(interp_, t->recipes[in.a]);
            break;
        }
    }
}

}  // namespace reck2::lean
