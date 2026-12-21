// The path builder (docs/spec/lean-code.md section 12; path.hpp). It sees
// each generic instruction before it executes, so the store still holds what
// the instruction reads: a guard takes its value from there, a test its seen
// result. It needs no value of a known slot: a known slot is never read into
// the branch, and the generic code's own branches, whose registers every read
// fixes, fold away. It writes down what the branch derives as it goes
// (derive.hpp): a write's value is read at the next step, once the write is
// done; the values are those of the building execution, which every later
// run of the branch writes again, its guards and tests having held.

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
      on_fail_(static_cast<std::int32_t>(exit)), events_(e.before->events), generic_(e.before->generic),
      path_(e.before->path) {}

void Builder::guard(Op op, std::uint32_t a, std::uint32_t b, std::uint32_t r) {
    guards_.push_back({op, r, a, b});
}

void Builder::write(program::Ref entry, Field field) {
    unfilled_.push_back(events_.size());
    events_.push_back({Event::Kind::Write, {entry, field}, {}});
}

SlotValue Builder::value_of(const Slot& s) const {
    const program::Module& m = interp_.module();
    const state::Store& store = interp_.store();
    const auto bit = [&s](const auto& table) -> std::uint32_t {
        for (const auto& [mask, field] : table)
            if (field == s.field)
                return mask;
        return 0;
    };
    const auto refs = [](const auto& list) { return std::vector<program::Ref>(list.begin(), list.end()); };
    const state::BehaviorState* b = store.behavior(m.as_behavior(s.entry));
    const state::LinkState* l = store.link(m.as_link(s.entry));
    switch (s.field) {
    case Field::Active:
    case Field::Waits:
    case Field::Queued:
        return {b && (b->flags & bit(FlagFields)) != 0 ? 1 : 0, {}};
    case Field::Io:
        return {interp::SchedulerSteps(interp_).io_active(m.as_io(s.entry)) ? 1 : 0, {}};
    case Field::Triggered:
    case Field::InDelayed:
        return {l && (l->old_flags & bit(LinkFields)) != 0 ? 1 : 0, {}};
    case Field::Countdown:
        return {l ? l->countdown : 0, {}};
    case Field::Delayed:
        return {0, b ? refs(b->delayed) : std::vector<program::Ref>()};
    case Field::Stack:
        return {0, b ? refs(b->stack) : std::vector<program::Ref>()};
    }
    return {};
}

// The scheduler state `in` reads and writes, slot by slot, as tier 0 does it
// (interpreter.cpp): from the store before it executes.
Accesses Builder::accesses(const Instr& in, std::int32_t pops) const {
    const program::Module& m = interp_.module();
    const state::Store& store = interp_.store();
    const state::BehaviorState& graph = *store.behavior(u_.behaviors[p_.graph].id);
    switch (in.op) {
    case Op::FlagTest:
    case Op::IoGet:
    case Op::DelayedAny:
        return {1, 0};
    case Op::FlagSet:
    case Op::FlagClear:
    case Op::IoSet:
    case Op::IoClear:
    case Op::LinkSet:
    case Op::LinkClear:
    case Op::StackClear:
    case Op::Push:
        return {0, 1};
    case Op::Insert:
        return {1, 1};
    case Op::Queue: {  // queue_link: the countdown and the bit read; written as needed, with the list
        const state::LinkState* ls = store.link(u_.links[in.a].id);
        if (!ls)
            return {};
        Accesses a{2, ls->countdown == 0 ? 1u : 0u};
        if ((ls->old_flags & state::link_old_flags::InDelayedList) == 0)
            a += Accesses{1, 2};
        return a;
    }
    case Op::Delayed: {  // walk_delayed: the list read and written; per link the bit, the countdown, ...
        Accesses a{1, 1};
        for (program::LinkId l : graph.delayed) {
            const program::Link* link = m.link(l);
            const state::LinkState* ls = store.link(l);
            if (!link || !ls)
                continue;
            a += Accesses{1, 2};
            if (static_cast<std::int16_t>(ls->countdown - 1) > 0)
                continue;
            a.writes += 2;  // ... and on reaching 0 the countdown again, the bit, the end's owner and the end
            if (const program::Io* end = m.io(link->end))
                a.writes += (store.behavior(end->owner) ? 1u : 0u) + (store.io(link->end) ? 1u : 0u);
        }
        return a;
    }
    case Op::Pop:
        return {1, !graph.stack.empty() && pops <= interp_.max_iterations() ? 1u : 0u};
    default:
        return {};
    }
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
    // Only a zero result tells the bits: on the branch, or at the exit.
    std::vector<Event> zero;
    for (const auto& [bit, field] : FlagFields)
        if ((reach & bit) != 0)
            zero.push_back({Event::Kind::Test, {u_.behaviors[row].id, field}, {}});
    if (seen) {  // the exit is taken on zero
        after.known[row] |= reach;
        after.reach[row] &= ~reach;
        test(Op::FlagTest, row, reach, seen, std::move(after), {}, std::move(zero), pc, pops);
    } else {
        k_.known[row] |= reach;
        k_.reach[row] &= ~reach;
        test(Op::FlagTest, row, reach, seen, std::move(after), std::move(zero), {}, pc, pops);
    }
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
    const Slot io{u_.ios[row].id, Field::Io};
    test(Op::IoGet, row, 0, now, k_, {{Event::Kind::Test, io, {now ? 1 : 0, {}}}},
         {{Event::Kind::Test, io, {now ? 0 : 1, {}}}}, pc, pops);
}

// A test in the body: the read into register 0, then a branch to an exit on
// the result not seen. The exit resumes the generic code at the read itself.
// `stay` and `leave` are the test's events on the branch and at the exit.
void Builder::test(Op read, std::uint32_t row, std::uint32_t mask, bool seen, Knowledge after,
                   std::vector<Event> stay, std::vector<Event> leave, std::uint32_t pc, std::int32_t pops) {
    ++tests_;
    ++path_.reads;
    PathExit e;
    e.pc = pc;
    e.pops = pops;
    e.kind = ExitKind::Unseen;
    e.tests = tests_;
    e.after = std::make_shared<const Knowledge>(std::move(after));
    Leaf before{events_, generic_, path_};
    before.events.insert(before.events.end(), leave.begin(), leave.end());
    e.before = std::make_shared<const Leaf>(std::move(before));
    events_.insert(events_.end(), stay.begin(), stay.end());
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
        write(l, Field::Triggered);
        write(l, Field::Countdown);
        if (static_cast<std::int16_t>(interp_.store().link(l)->countdown - 1) > 0)
            continue;
        write(l, Field::InDelayed);
        const program::Io* end = m.io(m.link(l)->end);
        if (!end)
            continue;
        if (const std::uint32_t io = row_of(u_.ios, m.link(l)->end); io < u_.ios.size())
            k_.io[io] = Knowledge::Known;
        if (const std::uint32_t b = row_of(u_.behaviors, end->owner); b < u_.behaviors.size()) {
            k_.known[b] |= bf::Active;
            k_.reach[b] &= ~bf::Active;
        }
        if (interp_.store().behavior(end->owner))
            write(end->owner, Field::Active);
        if (interp_.store().io(m.link(l)->end))
            write(m.link(l)->end, Field::Io);
    }
    write(u_.behaviors[p_.graph].id, Field::Delayed);
}

// What a local call may change among the slots of this procedure: a block's
// own flag bits (OwnFlagBits) and IOs; a local sub-graph's flag bits and IOs
// (all below it is not this procedure's, the graph being closed). For the
// derivation, a call of a block or of a sub-graph, whose branch takes its
// place (derive.hpp).
void Builder::called(std::uint32_t row) {
    const program::Behavior& b = *interp_.module().behavior(u_.behaviors[row].id);
    const bool graph = b.kind == program::BehaviorKind::Graph && (b.flags & bf::UseFunction) == 0;
    events_.push_back({graph ? Event::Kind::Graph : Event::Kind::Call, {u_.behaviors[row].id, Field::Active}, {}});
    k_.known[row] &= ~OwnFlagBits;
    k_.reach[row] |= OwnFlagBits;
    for (const std::vector<program::IoId>* list : {&b.inputs, &b.outputs})
        for (program::IoId io : *list)
            if (const std::uint32_t r = row_of(u_.ios, io); r < u_.ios.size())
                k_.io[r] = Knowledge::Reach;
}

void Builder::step(std::uint32_t pc, const Instr& in, std::int32_t pops) {
    for (const std::size_t i : unfilled_)
        events_[i].value = value_of(events_[i].slot);
    unfilled_.clear();
    if (state_ != State::Building)
        return;
    if (std::exchange(answered_, false))
        return;  // the read the exit repeats: taking the exit answered it
    const Accesses a = accesses(in, pops);
    generic_ += a;
    const program::Ref graph = u_.behaviors[p_.graph].id;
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
        for (const auto& [bit, field] : FlagFields)
            if ((in.b & bit) != 0)
                write(u_.behaviors[in.a].id, field);
        break;
    case Op::IoSet:
    case Op::IoClear:
        k_.io[in.a] = Knowledge::Known;
        write(u_.ios[in.a].id, Field::Io);
        break;
    case Op::LinkSet:
    case Op::LinkClear:  // only the triggered-this-frame bit, which nothing reads
        for (const auto& [bit, field] : LinkFields)
            if ((in.b & bit) != 0)
                write(u_.links[in.a].id, field);
        break;
    case Op::Queue: {
        if (!touch_link(in.a))
            return give_up();
        touch_list();
        // queue_link writes the countdown when it is 0, the bit and the list
        // when the bit is clear.
        const state::LinkState& ls = *interp_.store().link(u_.links[in.a].id);
        if (ls.countdown == 0)
            write(u_.links[in.a].id, Field::Countdown);
        if ((ls.old_flags & state::link_old_flags::InDelayedList) == 0) {
            write(u_.links[in.a].id, Field::InDelayed);
            write(graph, Field::Delayed);
        }
        break;
    }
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
        write(graph, Field::Stack);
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
        ++path_.writes;
        write(graph, Field::Stack);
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
    path_ += a;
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
    // Every run of the branch reads its guards at its start, before its
    // exits and its ret.
    path_.reads += b.guards;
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
        Leaf before = *e.before;
        before.path.reads += b.guards;
        e.before = std::make_shared<const Leaf>(std::move(before));
    }
    if (!body_.empty() && body_.back().op == Op::Ret)
        b.leaf = std::make_shared<const Leaf>(Leaf{std::move(events_), generic_, path_});
    b.lists = std::move(lists_);
    b.exits = std::move(exits_);
    b.tests = tests_;
    return b;
}

}  // namespace reck2::lean
