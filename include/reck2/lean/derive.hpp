#pragma once

// The derived change of an execution (docs/spec/lean-code.md section 13,
// docs/impl/n3-compile.md C5): what the paths an execution ran say about each
// scheduler slot of its root, without looking at the state it left.
//
// A branch of a tree (the code from the tree's entry to one of its rets)
// carries its events in order: the scheduler's writes with the values they
// write, the tests after a call with the values the branch goes on with, its
// local calls of blocks, and its calls of local sub-graphs. An execution that
// ran every graph Execute on a path to its end is the root graph's branch with
// each sub-graph call replaced by the branch that sub-graph's Execute ran, and
// derive() walks that once with three rules:
// - a write makes the slot exact, with the written value;
// - a local call of a block makes what it may change (lean::reach: its own
//   ACTIVE and WAITSFORMESSAGE, its IOs, the parameters) "may";
// - a test of a "may" slot makes it exact again, with the value tested.
// Every other slot of the root is rest: the execution leaves it as it was.

#include <array>
#include <cstdint>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <string_view>
#include <utility>
#include <vector>

#include "reck2/program/flags.hpp"
#include "reck2/program/ids.hpp"
#include "reck2/program/program.hpp"
#include "reck2/state/store.hpp"
#include "reck2/value/values.hpp"

namespace reck2::lean {

// A scheduler slot (section 3), by entry: a state bit of a behaviour's flags,
// an IO's active bit, a link's two bits and its countdown, a graph's delayed
// list and stack.
enum class Field : std::uint8_t { Active, Waits, Queued, Io, Triggered, InDelayed, Countdown, Delayed, Stack };
inline constexpr std::array<std::string_view, 9> FieldNames = {
    "active", "waits", "queued", "io", "triggered", "in delayed list", "countdown", "delayed list", "stack"};

struct Slot {
    program::Ref entry;
    Field field = Field::Active;

    bool operator==(const Slot&) const = default;
};

inline bool operator<(const Slot& a, const Slot& b) {
    if (a.entry.index != b.entry.index)
        return a.entry.index < b.entry.index;
    if (a.entry.generation != b.entry.generation)
        return a.entry.generation < b.entry.generation;
    return a.field < b.field;
}

// The scheduler's bits of the two words that hold several slots.
inline constexpr std::array<std::pair<std::uint32_t, Field>, 3> FlagFields = {{
    {program::behavior_flags::Active, Field::Active},
    {program::behavior_flags::WaitsForMessage, Field::Waits},
    {program::behavior_flags::Reserved0, Field::Queued},
}};
inline constexpr std::array<std::pair<std::uint32_t, Field>, 2> LinkFields = {{
    {state::link_old_flags::InDelayedList, Field::InDelayed},
    {state::link_old_flags::TriggeredThisFrame, Field::Triggered},
}};

// A slot's value: a bit or a countdown, or a list (Delayed, Stack).
struct SlotValue {
    std::int32_t value = 0;
    std::vector<program::Ref> list;

    bool operator==(const SlotValue&) const = default;
};

struct Event {
    enum class Kind : std::uint8_t {
        Write,  // the scheduler wrote `slot`; `value` is what it holds after
        Test,   // a test after a call went on with `slot` == `value`
        Call,   // a local call of the block `slot.entry`
        Graph,  // a call of the local sub-graph `slot.entry`
    };
    Kind kind = Kind::Write;
    Slot slot;
    SlotValue value;
};

// Scheduler state read and written, slot by slot (one ftst is one read; a
// queue is the reads and writes CKBehaviorLink's delayed branch makes), for
// the count report.
struct Accesses {
    std::uint64_t reads = 0;
    std::uint64_t writes = 0;

    Accesses& operator+=(const Accesses& o) {
        reads += o.reads;
        writes += o.writes;
        return *this;
    }
};

// A branch's events, and what it costs: the accesses of the generic code
// along it (one for one tier 0's: lean-code.md section 2) and its own
// (guards, tests, writes).
struct Leaf {
    std::vector<Event> events;
    Accesses generic;
    Accesses path;
};

// What one graph Execute ran on a path to its end: its branch, the guards it
// read in trees that did not take the entry state, and the Executes of the
// sub-graphs its calls ran, in order.
struct Ran {
    std::shared_ptr<const Leaf> leaf;
    std::uint64_t missed = 0;
    std::vector<Ran> subs;
};

struct Derived {
    std::map<Slot, SlotValue> exact;
    std::set<Slot> may;
    std::vector<program::Ref> params;  // the parameter entries a local call may change, sorted by number
    Accesses tier0;                    // the generic code's accesses (tier 0's)
    Accesses path;                     // the paths', misses included
};

// The derived change of an execution, from the program as it is now (the
// local calls' reach). nullopt when the sub-graph Executes do not match the
// branch's sub-graph calls.
std::optional<Derived> derive(const Ran& ran, const program::Module& m, const value::Values& values);

}  // namespace reck2::lean
