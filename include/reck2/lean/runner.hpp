#pragma once

// Tier 1 (docs/spec/lean-code.md section 7): runs graph Executes on lean
// code, as the interpreter's Tier1. One Runner per VM, beside its
// interpreter; the interpreter asks it only after set_tier1, so tier 0 alone
// is the default.
//
// A root graph's Execute uses the unit lowered at the root's current
// structure version, lowering it again when the version moved; a sub-graph's
// Execute runs only under its root's current unit, otherwise tier 0 does it.
// After every call the root's version is compared again; when it moved, the
// rest of the graph's Execute is handed back to tier 0. A unit lives as long
// as an activation of one of its procedures holds it.
//
// A closed graph's Execute first tries the path trees built for it (section
// 12): the first tree whose entry guards hold runs; before an opaque call it
// leaves the rest to tier 0, at any other exit to the generic code. With no
// tree taking the entry state, the generic code runs and a new tree is built
// beside it, while the graph's budget lasts; an exit
// whose test saw a result no branch has yet is continued into a new branch
// the same way. The trees belong to the unit and go with it. A tree holds
// the scheduler's writes back and writes them by recipes where the state must
// be true (section 14): before a local call, at an exit, at a hand-back, at
// its ret.
//
// Deriving (set_derive, section 13): the Runner keeps, per outermost graph
// Execute, the branches it and the sub-graph Executes in it ran, when every
// one of them ran on a path to its end (take_ran; derive.hpp derives from it).

#include <array>
#include <cstdint>
#include <deque>
#include <map>
#include <memory>
#include <optional>
#include <span>
#include <string_view>
#include <utility>
#include <vector>

#include "reck2/interp/interpreter.hpp"
#include "reck2/lean/derive.hpp"
#include "reck2/lean/unit.hpp"
#include "reck2/program/ids.hpp"

namespace reck2::lean {

// How an Execute left a path (section 12).
enum class ExitKind : std::uint8_t {
    Stop,    // before an opaque call or a sub-graph that is not local
    Unseen,  // a test saw a result no branch of the tree had
    Guard,   // a continued branch's guard at its branch point did not hold
    Forced,  // a forced exit (set_force_exits)
};
inline constexpr std::size_t ExitKindCount = 4;
inline constexpr std::array<std::string_view, ExitKindCount> ExitKindNames = {"stop", "unseen", "guard", "forced"};

// Most branches (trees and continued branches) one graph gets under one
// unit. A bound against runaway building, not a tuning knob.
inline constexpr std::uint32_t BranchBudget = 64;

struct Counts {
    std::uint64_t roots = 0;                            // roots lowered (made or refused) for the first time
    std::uint64_t lowered = 0;                          // units made
    std::array<std::uint64_t, RefusalCount> refused{};  // lowerings refused, by reason
    std::uint64_t relowered = 0;  // lowerings of a root whose last lowering was at another version
    std::uint64_t dropped = 0;    // lowerings drop_units forgot
    std::uint64_t runs = 0;                             // graph Executes a procedure ran
    std::uint64_t hand_backs = 0;                       // of those, handed back (section 6); not a stop's
    std::uint64_t not_run = 0;                          // graph Executes left to tier 0 whole
    // Paths (section 12), among `runs`.
    std::uint64_t not_closed = 0;  // Executes of a graph that is not closed: generic code only
    std::uint64_t on_path = 0;     // Executes that ran a tree to a ret
    std::array<std::uint64_t, ExitKindCount> exits{};  // Executes that left a tree, by how
    std::uint64_t no_tree = 0;     // Executes of a closed graph no tree took
    std::uint64_t over_budget = 0;  // of those, the graph's budget was spent: nothing built
    std::uint64_t trees = 0;        // trees built
    std::uint64_t continued = 0;    // branches built at an exit
    std::uint64_t branch_guards = 0;  // the guards those compare at their branch point
    std::uint64_t given_up = 0;     // builds given up (the loop limit, a hand-back, a link without a row)
};

// The paths of one graph under its root's current unit (paths()).
struct GraphPaths {
    program::BehaviorId root;
    program::BehaviorId graph;
    std::uint32_t trees = 0;
    std::uint32_t branches = 0;  // trees and continued branches
    std::uint32_t branch_guards = 0;
};

struct Branch;
struct Compiled;
struct PathExit;
class Builder;

class Runner final : public interp::Tier1 {
public:
    explicit Runner(interp::Interpreter& interp);
    Runner(const Runner&) = delete;
    Runner& operator=(const Runner&) = delete;
    ~Runner();

    interp::GraphRun run_graph(state::BehaviorRecord& graph) override;

    // Brings the lowering of root script `root` up to date, as the next graph
    // Execute of it would (nothing when it is current or `root` is not a root
    // graph), so that a driver can time lowering apart from execution.
    void lower_root(program::BehaviorId root);

    // Whoever writes the program past the edit operations calls one of these
    // after the write (docs/spec/lean-code.md section 6): such a write may
    // leave a root's structure version where it was. Never called while a
    // graph Executes. The first forgets the lowerings the write can have made
    // wrong: those of a root among `entries` and those whose unit has a row
    // for one of them (by entry number, whatever the generation; a link row
    // also stands for the link's end, which a delayed link's end has no row
    // of its own for). The second
    // forgets every lowering, for a write whose entries are not known.
    void drop_units(std::span<const program::Ref> entries);
    void drop_units();

    // A check (section 12): every run through a tree leaves at one of the
    // tests it passes, in turn by the tree's runs, even where the test says
    // stay. Leaving is always correct, so nothing else may change. A forced
    // exit is never continued.
    void set_force_exits(bool on) { force_exits_ = on; }

    // Keep the branches each outermost graph Execute ran (section 13); to be
    // set before the first Execute, for a branch built without it has no events.
    void set_derive(bool on) { derive_ = on; }
    // What the last outermost graph Execute ran, when every graph Execute in
    // it ran on a path to its end; once. A root that a kernel executes after
    // tier 1 left the outer Execute to tier 0 counts as outermost.
    std::optional<Ran> take_ran() { return std::exchange(ran_, std::nullopt); }

    const Counts& counts() const { return counts_; }
    // Per graph with a tree, under the current units, by root number.
    std::vector<GraphPaths> paths() const;
    // Distinct exits a forced exit was taken at, and the test exits there are,
    // under the current units.
    std::pair<std::uint64_t, std::uint64_t> forced_exits() const;

private:
    // A root's last lowering: the version it was made at, and the unit with
    // its paths (none: refused or dropped).
    struct Lowered {
        enum class State : std::uint8_t { None, Current, Dropped };
        State state = State::None;
        std::uint32_t version = 0;
        std::unique_ptr<Compiled> code;
    };
    using RootKey = std::pair<std::uint32_t, std::uint32_t>;  // the root's number and generation
    // Where a graph's procedure is.
    struct Place {
        Compiled* code = nullptr;
        std::uint32_t proc = 0;
        std::uint32_t generation = 0;  // the graph's
    };
    // A graph Execute in progress, when deriving: what it ran so far, and
    // whether every graph Execute in it ran on a path.
    struct Taking {
        Ran ran;
        bool on_path = true;
    };

    const Place* place(program::BehaviorId graph);
    void forget(Lowered& l);
    void retire(Lowered& l);
    void taken(bool root, std::optional<Ran> ran);
    interp::GraphRun execute(Compiled& c, std::uint32_t proc, state::BehaviorRecord& graph, Ran* ran);
    bool enters(const Branch& b, const state::BehaviorState& graph) const;
    interp::GraphRun on_tree(Compiled& c, std::uint32_t proc, state::BehaviorRecord& graph, Branch& tree, Ran* ran);
    interp::GraphRun leave(Compiled& c, std::uint32_t proc, state::BehaviorRecord& graph, Branch& tree, PathExit& e,
                           ExitKind how);
    interp::GraphRun generic(Compiled& c, std::uint32_t proc, state::BehaviorRecord& graph, std::uint32_t pc,
                             std::int32_t pops, Builder* b, Branch* tree, PathExit* e = nullptr);
    interp::GraphRun run(const Compiled& c, const Procedure& p, state::BehaviorRecord& graph, std::uint32_t pc,
                         std::int32_t pops, Builder* b);

    interp::Interpreter& interp_;
    std::map<RootKey, Lowered> units_;
    std::vector<Place> places_;                       // by the graph's entry number, under the current units
    std::uint32_t running_ = 0;                       // graph Executes in progress
    std::vector<std::unique_ptr<Compiled>> retired_;  // out of use, but maybe running still
    Counts counts_;
    bool force_exits_ = false;
    bool derive_ = false;
    std::deque<Taking> taking_;
    std::optional<Ran> ran_;
};

}  // namespace reck2::lean
