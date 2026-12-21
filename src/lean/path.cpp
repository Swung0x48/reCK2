// The path builder (docs/spec/lean-code.md section 12; path.hpp). It sees
// each generic instruction before it executes, so the store still holds what
// the instruction reads: a guard takes its value from there, a test its seen
// result. It needs no value of a known slot: a known slot is never read into
// the branch, and the generic code's own branches, whose registers every read
// fixes, fold away.

#include "path.hpp"

#include <algorithm>
#include <utility>

#include "reck2/lean/signature.hpp"
#include "reck2/program/flags.hpp"
#include "reck2/state/store.hpp"

namespace reck2::lean {

using program::BehaviorId;
namespace bf = program::behavior_flags;

namespace {

// The flag bits the scheduler reads and writes (section 3).
constexpr std::uint32_t SchedulerBits = bf::Active | bf::WaitsForMessage | bf::Reserved0;

template <typename Row, typename Id>
std::uint32_t row_of(const std::vector<Row>& rows, Id id) {
    for (std::uint32_t i = 0; i < rows.size(); ++i)
        if (rows[i].id == id)
            return i;
    return static_cast<std::uint32_t>(rows.size());
}

}  // namespace

Builder::Builder(interp::Interpreter& interp, const Unit& u, const Procedure& p)
    : interp_(interp), u_(u), p_(p), k_(u) {}

Builder::Builder(interp::Interpreter& interp, const Unit& u, const Procedure& p, std::uint32_t exit, const PathExit& e)
    : interp_(interp), u_(u), p_(p), k_(*e.after), tests_(e.tests), answered_(true),
      on_fail_(static_cast<std::int32_t>(exit)) {}

void Builder::guard(Op op, std::uint32_t a, std::uint32_t b, std::uint32_t r) {
    guards_.push_back({op, r, a, b});
}

// ftst: the known bits decide when one of them is set; the bits no call has
// reached are guarded; the bits a call reached are tested, and only a zero
// result tells their values.
void Builder::read_flags(std::uint32_t pc, std::uint32_t row, std::uint32_t mask, std::int32_t pops) {
    const std::uint32_t now = interp::SchedulerSteps(interp_).flags(u_.behaviors[row].id);
    const std::uint32_t known = k_.known[row] & mask;
    if ((now & known) != 0)
        return;
    const std::uint32_t reach = k_.reach[row] & mask & ~known;
    const std::uint32_t unknown = mask & ~known & ~reach;
    if (unknown != 0) {
        guard(Op::GuardFlags, row, unknown, now & unknown);
        k_.known[row] |= unknown;
        if ((now & unknown) != 0)
            return;
    }
    if (reach == 0)
        return;
    const bool seen = (now & reach) != 0;
    Knowledge after = k_;
    if (seen) {  // the exit is taken on zero
        after.known[row] |= reach;
        after.reach[row] &= ~reach;
    } else {
        k_.known[row] |= reach;
        k_.reach[row] &= ~reach;
    }
    test(Op::FlagTest, row, reach, seen, std::move(after), pc, pops);
}

void Builder::read_io(std::uint32_t pc, std::uint32_t row, std::int32_t pops) {
    const bool now = interp::SchedulerSteps(interp_).io_active(u_.ios[row].id);
    if (k_.io[row] == Knowledge::Known)
        return;
    if (k_.io[row] == Knowledge::Unknown) {
        guard(Op::GuardIo, row, 0, now ? 1 : 0);
        k_.io[row] = Knowledge::Known;
        return;
    }
    k_.io[row] = Knowledge::Known;
    test(Op::IoGet, row, 0, now, k_, pc, pops);
}

// A test in the body: the read into register 0, then a branch to an exit on
// the result not seen. The exit resumes the generic code at the read itself.
void Builder::test(Op read, std::uint32_t row, std::uint32_t mask, bool seen, Knowledge after, std::uint32_t pc,
                   std::int32_t pops) {
    ++tests_;
    PathExit e;
    e.pc = pc;
    e.pops = pops;
    e.kind = ExitKind::Unseen;
    e.tests = tests_;
    e.after = std::make_shared<const Knowledge>(std::move(after));
    body_.push_back({read, 0, row, mask});
    body_.push_back({seen ? Op::BranchFalse : Op::BranchTrue, 0, static_cast<std::uint32_t>(exits_.size()), 0});
    exits_.push_back(std::move(e));
}

bool Builder::touch_link(std::uint32_t row) {
    if (k_.link[row])
        return true;
    const state::LinkState* ls = interp_.store().link(u_.links[row].id);
    if (!ls)
        return false;
    guard(Op::GuardLink, row, 0, delay_state(*ls));
    k_.link[row] = true;
    return true;
}

void Builder::touch_list() {
    if (k_.list)
        return;
    guard(Op::GuardList, static_cast<std::uint32_t>(lists_.size()), 0, 0);
    lists_.push_back(interp_.store().behavior(u_.behaviors[p_.graph].id)->delayed);
    k_.list = true;
}

// The delayed-list walk (walk_delayed): reads the list and each listed link's
// countdown; a link reaching 0 sets its end and the end's owner's ACTIVE.
void Builder::delayed() {
    touch_list();
    const program::Module& m = interp_.module();
    for (program::LinkId l : interp_.store().behavior(u_.behaviors[p_.graph].id)->delayed) {
        const std::uint32_t row = row_of(u_.links, l);
        if (row == u_.links.size() || !touch_link(row))
            return give_up();  // a link the unit has no row for (queued under another version)
        if (static_cast<std::int16_t>(interp_.store().link(l)->countdown - 1) > 0)
            continue;
        const program::Io* end = m.io(m.link(l)->end);
        if (!end)
            continue;
        if (const std::uint32_t io = row_of(u_.ios, m.link(l)->end); io < u_.ios.size())
            k_.io[io] = Knowledge::Known;
        if (const std::uint32_t b = row_of(u_.behaviors, end->owner); b < u_.behaviors.size()) {
            k_.known[b] |= bf::Active;
            k_.reach[b] &= ~bf::Active;
        }
    }
}

// What a local call may change among the slots of this procedure: a block's
// own flag bits (OwnFlagBits) and IOs; a local sub-graph's flag bits and IOs
// (all below it is not this procedure's, the graph being closed).
void Builder::called(std::uint32_t row) {
    const program::Behavior& b = *interp_.module().behavior(u_.behaviors[row].id);
    k_.known[row] &= ~OwnFlagBits;
    k_.reach[row] |= OwnFlagBits;
    for (const std::vector<program::IoId>* list : {&b.inputs, &b.outputs})
        for (program::IoId io : *list)
            if (const std::uint32_t r = row_of(u_.ios, io); r < u_.ios.size())
                k_.io[r] = Knowledge::Reach;
}

void Builder::step(std::uint32_t pc, const Instr& in, std::int32_t pops) {
    if (state_ != State::Building)
        return;
    if (std::exchange(answered_, false))
        return;  // the read the exit repeats: taking the exit answered it
    switch (in.op) {
    case Op::FlagTest:
        read_flags(pc, in.a, in.b, pops);
        return;
    case Op::IoGet:
        read_io(pc, in.a, pops);
        return;
    case Op::FlagSet:
    case Op::FlagClear:
        k_.known[in.a] |= in.b & SchedulerBits;
        k_.reach[in.a] &= ~in.b;
        break;
    case Op::IoSet:
    case Op::IoClear:
        k_.io[in.a] = Knowledge::Known;
        break;
    case Op::LinkSet:
    case Op::LinkClear:  // only the triggered-this-frame bit, which nothing reads
        break;
    case Op::Queue:
        if (!touch_link(in.a))
            return give_up();
        touch_list();
        break;
    case Op::Delayed:
        delayed();
        if (state_ != State::Building)
            return;
        break;
    case Op::DelayedAny:
        touch_list();
        return;
    case Op::StackClear:
    case Op::Push:
    case Op::Insert:
        break;
    case Op::Pop: {
        const std::vector<BehaviorId>& stack = interp_.store().behavior(u_.behaviors[p_.graph].id)->stack;
        if (stack.empty())
            return;  // to the tail
        if (pops > interp_.max_iterations())
            return give_up();  // the loop limit: no tree
        const auto sub = std::find_if(p_.subs.begin(), p_.subs.end(),
                                      [&](const SubLabel& s) { return u_.behaviors[s.row].id == stack.back(); });
        if (sub == p_.subs.end())
            return give_up();  // tier 0 takes the rest
        if (!sub->local) {
            // An opaque call: the branch ends before the pop.
            PathExit e;
            e.pc = pc;
            e.pops = pops;
            e.tests = tests_;
            body_.push_back({Op::Exit, 0, static_cast<std::uint32_t>(exits_.size()), 0});
            exits_.push_back(std::move(e));
            state_ = State::Done;
            return;
        }
        last_pop_ = pops;
        body_.push_back({Op::StackPop, 0, 0, 0});
        return;
    }
    case Op::Branch:
    case Op::BranchTrue:
    case Op::BranchFalse:
        return;
    case Op::Call:
        body_.push_back(in);
        called(in.a);
        return;
    case Op::Ret:
        state_ = State::Done;
        break;
    default:
        return give_up();  // path code is not generic code
    }
    body_.push_back(in);
}

// The branch's guards hold at its start, so at each of its exits a slot no
// write and no call had touched by then still has its guarded value: a branch
// continued there knows it without a guard of its own.
void Builder::learn_guards(Knowledge& k) const {
    for (const Instr& g : guards_) {
        switch (g.op) {
        case Op::GuardFlags:
            k.known[g.a] |= g.b & ~k.reach[g.a];
            break;
        case Op::GuardIo:
            if (k.io[g.a] == Knowledge::Unknown)
                k.io[g.a] = Knowledge::Known;
            break;
        case Op::GuardLink:
            k.link[g.a] = true;
            break;
        case Op::GuardList:
            k.list = true;
            break;
        default:
            break;
        }
    }
}

// The branch's code: [onfail], the guards, the loop limit's guard, the body,
// then one exit instruction per test; a test's branch and a stop's exit are
// made to name their exit's instruction and index.
Branch Builder::take() {
    Branch b;
    if (on_fail_ >= 0)
        b.code.push_back({Op::OnFail, 0, static_cast<std::uint32_t>(on_fail_), 0});
    b.code.insert(b.code.end(), guards_.begin(), guards_.end());
    if (last_pop_ >= 0)
        b.code.push_back({Op::GuardLimit, static_cast<std::uint32_t>(last_pop_), 0, 0});
    b.guards = static_cast<std::uint32_t>(b.code.size()) - (on_fail_ >= 0 ? 1u : 0u);
    const std::uint32_t body = static_cast<std::uint32_t>(b.code.size());
    b.code.insert(b.code.end(), body_.begin(), body_.end());
    const std::uint32_t end = static_cast<std::uint32_t>(b.code.size());
    for (std::uint32_t i = body; i < end; ++i) {
        const Op op = b.code[i].op;
        const std::uint32_t k = b.code[i].a;
        if (op == Op::Exit) {
            exits_[k].pos = i;
        } else if (op == Op::BranchTrue || op == Op::BranchFalse) {
            exits_[k].pos = static_cast<std::uint32_t>(b.code.size());
            b.code[i].a = exits_[k].pos;
            b.code.push_back({Op::Exit, 0, k, 0});
        }
    }
    for (PathExit& e : exits_) {
        if (!e.after)
            continue;
        Knowledge k = *e.after;
        learn_guards(k);
        e.after = std::make_shared<const Knowledge>(std::move(k));
    }
    b.lists = std::move(lists_);
    b.exits = std::move(exits_);
    b.tests = tests_;
    return b;
}

}  // namespace reck2::lean
