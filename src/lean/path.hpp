#pragma once

// Paths (docs/spec/lean-code.md section 12): per closed graph, trees of
// straight lean code for the entry states seen, built while the generic code
// runs. Internal to the lean module: the Runner owns the trees and runs them.
//
// A branch is the generic code of one execution with every read of a
// scheduler slot folded, guarded or tested and every write held back (below):
// - a slot the branch wrote, guarded or tested since its start, and no call
//   since can have changed, is known: its read is folded away;
// - a slot no write and no call since the branch's start touched is guarded:
//   compared with the value seen, at the branch's start (the tree's entry for
//   its first branch, the branch point for a continued one), before anything
//   is written;
// - a slot a call since can have changed (the called block's own flag bits
//   and IOs; a local sub-graph's flag bits and IOs) is tested where it is read:
//   the branch goes on with the value seen, the other value leaves through an
//   exit, which a later execution taking it may continue into a new branch.
// A pop reads only the stack, which the branch knows from its scan on, so it
// becomes a counted pop; the loop limit becomes one guard of the pops a branch
// makes. An opaque call (or a sub-graph that is not local) ends the branch
// with an exit before the pop.
//
// The scheduler's writes are held back (C6, docs/spec/lean-code.md section
// 14): a branch writes, as a recipe of constants, only where the state must
// be true: before a local call the called block's (or local sub-graph's) own
// flag bits and IOs; at an exit, and where a call hands back, every write
// held back; at its ret, those whose value the store is not known to hold.
// Every value is known when the branch is built: it is the value tier 0
// wrote in the building execution, and every later run of the branch, its
// guards and tests having held, writes the same.
//
// The builder also writes down what a branch derives (derive.hpp): its events
// in order, each write's value taken from the store once the write is done,
// and the scheduler state accesses of the generic code beside its own.

#include <cstdint>
#include <map>
#include <memory>
#include <utility>
#include <vector>

#include "reck2/interp/interpreter.hpp"
#include "reck2/lean/derive.hpp"
#include "reck2/lean/runner.hpp"
#include "reck2/lean/unit.hpp"
#include "reck2/program/ids.hpp"
#include "reck2/state/store.hpp"

namespace reck2::lean {

// A link's delay state as GuardLink compares it: the countdown in the low 16
// bits, the in-the-delayed-list bit at bit 16.
inline std::uint32_t delay_state(const state::LinkState& ls) {
    return static_cast<std::uint16_t>(ls.countdown) |
           ((ls.old_flags & state::link_old_flags::InDelayedList) != 0 ? 0x10000u : 0u);
}

// Held-back writes to put into the store, slot by slot (section 14).
using Recipe = std::vector<std::pair<Slot, SlotValue>>;

// Writes a recipe, through the steps tier 0 writes with (an entry without
// state takes no write).
void put(interp::Interpreter& interp, const Recipe& r);

// What a branch knows of its procedure's slots at one point, by row; and, by
// slot, the writes it holds back and what the store holds where it knows.
struct Knowledge {
    std::vector<std::uint32_t> known;  // per behaviour row: scheduler bits known
    std::vector<std::uint32_t> reach;  // per behaviour row: scheduler bits a call since may have changed
    enum Io : std::uint8_t { Unknown, Known, Reach };
    std::vector<Io> io;                // per IO row
    std::vector<bool> link;            // per link row: countdown and in-the-delayed-list bit known
    bool list = false;                 // the graph's delayed list known
    std::map<Slot, SlotValue> pending;  // written by the branch, not yet in the store
    std::map<Slot, SlotValue> stored;   // what the store holds

    explicit Knowledge(const Unit& u)
        : known(u.behaviors.size()), reach(u.behaviors.size()), io(u.ios.size()), link(u.links.size()) {}
};

// One exit of a tree: where the generic code takes over, with the pops made.
struct PathExit {
    std::uint32_t pc = 0;  // in the unit's code: the read the test repeats, or the pop before an opaque call
    std::int32_t pops = 0;
    ExitKind kind = ExitKind::Stop;  // Stop or Unseen
    std::uint32_t pos = 0;           // its exit instruction in the tree's code
    std::uint32_t recipe = 0;        // the tree's recipe of every write held back here
    std::uint32_t tests = 0;         // tests passed on the way to it, the one leading here included
    std::shared_ptr<const Knowledge> after;  // Unseen: what a branch continued here knows
    std::shared_ptr<const Leaf> before;      // Unseen: what the tree's code did up to here, the test's other value included
    bool continued = false;
    bool forced = false;  // a forced exit was taken here
};

struct Tree {
    std::vector<Instr> code;  // entry guards, then the first branch; continued branches appended
    std::vector<std::shared_ptr<const Leaf>> leaves;  // per ret, the one its `a` names
    std::vector<std::vector<program::LinkId>> lists;  // the constants of GuardList
    std::vector<Recipe> recipes;                      // of Put, of the exits, of the calls' hand-backs
    std::vector<PathExit> exits;
    std::uint32_t tests = 0;  // the most tests one run through it passes
    std::uint64_t runs = 0;   // runs that passed its entry guards (the forced-exit rotation)
};

// A branch the Builder made, in its own numbering: positions from the
// branch's first instruction, exits, lists and recipes from 0.
struct Branch {
    std::vector<Instr> code;
    std::vector<std::vector<program::LinkId>> lists;
    std::vector<Recipe> recipes;
    std::vector<PathExit> exits;
    std::uint32_t guards = 0;  // guards at its start, the loop limit's included
    std::uint32_t tests = 0;   // tests from the tree's entry to its end
    std::shared_ptr<const Leaf> leaf;  // when it ends with a ret
};

// Follows one execution of the generic code of procedure `p` from a start
// (the scan, or an Unseen exit) and makes the branch it took. step() is
// called before each generic instruction executes, with the pops made so far.
class Builder {
public:
    enum class State : std::uint8_t { Building, Done, GaveUp };

    // A tree's first branch.
    Builder(interp::Interpreter& interp, const Unit& u, const Procedure& p);
    // A branch continued at Unseen exit `exit` of a tree.
    Builder(interp::Interpreter& interp, const Unit& u, const Procedure& p, std::uint32_t exit, const PathExit& e);

    void step(std::uint32_t pc, const Instr& in, std::int32_t pops);
    State state() const { return state_; }
    Branch take();

private:
    void guard(Op op, std::uint32_t a, std::uint32_t b, std::uint32_t r);
    void read_flags(std::uint32_t pc, std::uint32_t row, std::uint32_t mask, std::int32_t pops);
    void read_io(std::uint32_t pc, std::uint32_t row, std::int32_t pops);
    void test(Op read, std::uint32_t row, std::uint32_t mask, bool seen, Knowledge after, std::vector<Event> stay,
              std::vector<Event> leave, std::uint32_t pc, std::int32_t pops);
    bool touch_link(std::uint32_t row);
    void touch_list();
    void delayed();
    void call(const Instr& in);
    void called(std::uint32_t row);
    std::uint32_t recipe(Recipe r);
    void give_up() { state_ = State::GaveUp; }
    void learn_guards(Knowledge& k) const;
    void write(program::Ref entry, Field field);
    SlotValue value_of(const Slot& s) const;
    Accesses accesses(const Instr& in, std::int32_t pops) const;

    interp::Interpreter& interp_;
    const Unit& u_;
    const Procedure& p_;
    Knowledge k_;
    std::vector<Instr> guards_;
    std::vector<Instr> body_;  // a test's branch and a stop's exit name an index of exits_
    std::vector<std::vector<program::LinkId>> lists_;
    std::vector<Recipe> recipes_;
    std::vector<PathExit> exits_;
    std::int32_t last_pop_ = -1;  // the pops made before this branch's last pop: its loop-limit guard
    std::uint32_t tests_ = 0;
    bool answered_ = false;       // the first read is the one the exit repeats: the exit answered it
    std::int32_t on_fail_ = -1;   // the exit a continued branch's guards leave through
    State state_ = State::Building;
    // What the branch derives (derive.hpp): from the tree's entry, a continued
    // branch's prefix included. The writes of the last instruction get their
    // values at the next step, when the store holds them.
    std::vector<Event> events_;
    std::vector<std::size_t> unfilled_;
    Accesses generic_;
    Accesses path_;  // without the guards, which are counted at take()
};

}  // namespace reck2::lean
