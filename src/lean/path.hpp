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
// What a branch compares and writes is bound when it is made: the addresses of
// the state words in this VM's store, with the bits and their values (C7,
// section 15). An address holds as long as the unit does: a record stays where
// it is until its entry is freed, which moves the root's structure version or
// goes with drop_units.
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
#include <optional>
#include <utility>
#include <vector>

#include "reck2/interp/interpreter.hpp"
#include "reck2/lean/derive.hpp"
#include "reck2/lean/runner.hpp"
#include "reck2/lean/unit.hpp"
#include "reck2/program/ids.hpp"
#include "reck2/state/store.hpp"

namespace reck2::lean {

// Values of scheduler slots, slot by slot: guards, and the held-back writes of
// a recipe (section 14).
using Recipe = std::vector<std::pair<Slot, SlotValue>>;

// Writes a recipe by handle, through the steps tier 0 writes with: for a
// hand-back, where the call before it may have freed entries.
void put(interp::Interpreter& interp, const Recipe& r);

// Bits of one word of the store.
struct Word {
    std::uint32_t* at = nullptr;
    std::uint32_t mask = 0;
    std::uint32_t value = 0;
};
struct Countdown {
    std::int16_t* at = nullptr;
    std::int16_t value = 0;
};

// A recipe bound to the store: the slots of one word are one Word. The lists
// are the graph's.
struct Bound {
    std::vector<Word> words;
    std::vector<Countdown> countdowns;
    std::optional<std::vector<program::LinkId>> delayed;
    std::optional<std::vector<program::BehaviorId>> stack;
};

inline bool holds(const Bound& b, const state::BehaviorState& graph) {
    for (const Word& w : b.words)
        if ((*w.at & w.mask) != w.value)
            return false;
    for (const Countdown& c : b.countdowns)
        if (*c.at != c.value)
            return false;
    return !b.delayed || graph.delayed == *b.delayed;
}

inline void put(const Bound& b, state::BehaviorState& graph) {
    for (const Word& w : b.words)
        *w.at = (*w.at & ~w.mask) | w.value;
    for (const Countdown& c : b.countdowns)
        *c.at = c.value;
    if (b.delayed)
        graph.delayed = *b.delayed;
    if (b.stack)
        graph.stack = *b.stack;
}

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

struct Branch;

// One exit of a branch: where the generic code, or before an opaque call tier
// 0, takes over, with the pops made.
struct PathExit {
    std::uint32_t pc = 0;  // in the unit's code: the read the test repeats, or the pop before an opaque call
    std::int32_t pops = 0;
    ExitKind kind = ExitKind::Stop;  // Stop or Unseen
    Bound recipe;                    // every write held back here
    std::uint32_t tests = 0;         // tests passed on the way to it, the one leading here included
    std::unique_ptr<Knowledge> after;  // Unseen: what a branch continued here knows
    Leaf before;                       // Unseen, deriving: the tree's events up to here, the test's other value included
    std::unique_ptr<Branch> next;  // Unseen: the branch continued here
    bool forced = false;           // a forced exit was taken here
};

// The instructions of a branch (section 12), after its guards.
struct Step {
    enum class Op : std::uint8_t {
        Put,   // write recipes[a]
        Call,  // Interpreter::execute of `callee`; hand_backs[a] when it changed the root's program
        Test,  // any of `word`'s bits set == (word.value != 0), else leave through exits[a]
        Stop,  // leave through exits[a]: an opaque call is next
        Ret,
    };
    Op op = Op::Ret;
    std::uint32_t a = 0;
    Word word = {};
    state::BehaviorRecord* callee = nullptr;
};

// What tier 0 needs to go on after a call that changed the root's program.
struct HandBack {
    program::BehaviorId callee;
    std::int32_t pops = 0;
    Recipe recipe;  // every write held back there
};

// Straight code from a start to a ret or a stop. The first branch of a tree
// starts at the graph's entry; one continued at an exit starts there. A tree
// is its first branch with those continued at its exits, and at theirs.
struct Branch {
    Bound guards;             // compared at its start, before anything is written
    std::int32_t limit = 0;   // the loop limit it needs: the pops made before its last one
    std::vector<Step> code;
    std::vector<Bound> recipes;
    std::vector<HandBack> hand_backs;
    std::vector<PathExit> exits;
    std::shared_ptr<const Leaf> leaf;  // deriving, when it ends with a ret
    std::uint32_t guard_count = 0;     // the slots and values its guards read, for the counts
    std::uint32_t tests = 0;  // tests from the tree's entry to its end; a tree's first branch: the most of any
    std::uint64_t runs = 0;   // a tree's first branch: runs its guards let in (the forced-exit rotation)
};

// Follows one execution of the generic code of procedure `p` from a start
// (the scan, or an Unseen exit) and makes the branch it took. step() is
// called before each generic instruction executes, with the pops made so far.
class Builder {
public:
    enum class State : std::uint8_t { Building, Done, GaveUp };

    // A tree's first branch. `derive`: keep its events for the derivation
    // (section 13).
    Builder(interp::Interpreter& interp, const Unit& u, const Procedure& p, bool derive);
    // A branch continued at Unseen exit `e`.
    Builder(interp::Interpreter& interp, const Unit& u, const Procedure& p, bool derive, const PathExit& e);

    void step(std::uint32_t pc, const Instr& in, std::int32_t pops);
    State state() const { return state_; }
    std::unique_ptr<Branch> take();

private:
    // A guard: the slot, the value seen, and its row (a list has none).
    struct Guard {
        Slot slot;
        SlotValue value;
        std::uint32_t row = 0;
    };
    Bound bind(const Recipe& r) const;
    void read_flags(std::uint32_t pc, std::uint32_t row, std::uint32_t mask, std::int32_t pops);
    void read_io(std::uint32_t pc, std::uint32_t row, std::int32_t pops);
    void test(std::uint32_t* word, std::uint32_t mask, bool seen, Knowledge after, std::vector<Event> stay,
              std::vector<Event> leave, std::uint32_t pc, std::int32_t pops);
    bool touch_link(std::uint32_t row);
    void touch_list();
    void delayed();
    void call(const Instr& in);
    void called(std::uint32_t row);
    void put_step(const Recipe& r);
    void give_up() { state_ = State::GaveUp; }
    void learn_guards(Knowledge& k) const;
    void write(program::Ref entry, Field field);
    SlotValue value_of(const Slot& s) const;
    Accesses accesses(const Instr& in, std::int32_t pops) const;

    interp::Interpreter& interp_;
    const Unit& u_;
    const Procedure& p_;
    const bool derive_;
    Knowledge k_;
    std::vector<Guard> guards_;
    std::unique_ptr<Branch> branch_ = std::make_unique<Branch>();  // all but the guards so far
    std::int32_t last_pop_ = -1;  // the pops made before this branch's last pop: its loop-limit guard
    std::uint32_t tests_ = 0;
    bool answered_ = false;       // the first read is the one the exit repeats: the exit answered it
    State state_ = State::Building;
    // The writes of the last instruction: their values are taken at the next
    // step, when the store holds them.
    std::vector<Slot> written_;
    // What the branch derives (derive.hpp): from the tree's entry, a continued
    // branch's prefix included; the guards' reads are added at take().
    Leaf leaf_;
};

}  // namespace reck2::lean
