#pragma once

// The graph state mirror (docs/spec/graph-bytecode.md section 8.2): the state
// of one root script listed item by item in a fixed order, one value per item.
// It is the common language with Ballanced: its exporter lists the same items
// in the same order, so the two compare item by item.

#include <cstdint>
#include <optional>
#include <span>
#include <vector>

#include "reck2/program/ids.hpp"
#include "reck2/program/program.hpp"
#include "reck2/state/store.hpp"

namespace reck2::state {

// Item kinds. 0 to 7 are the kinds of the N0 census walk
// (CKBehavior::DiagItems in experiments/scripts/apply_n0_census.py).
enum class ItemKind : std::uint8_t {
    BehaviorFlags = 0,
    InputIo = 1,
    OutputIo = 2,
    LocalParam = 3,
    OutputParam = 4,
    Link = 5,
    OperationOutput = 6,
    GraphBookkeeping = 7,
    InputParam = 8,
    TargetParam = 9,
    OperationInput = 10,
};

// One position of the walk: what kind of item, which entry (as the list holds
// it: possibly empty or stale; empty for the three positions of an operations
// list entry that is not an operation), and the behaviour whose item it is.
struct ItemRef {
    ItemKind kind;
    program::Ref entry;
    program::BehaviorId behavior;

    bool operator==(const ItemRef&) const = default;
};

// One item with its value (encodings in the spec section). An empty value
// means the position holds no entry with state: an empty or stale handle.
struct Item {
    ItemKind kind;
    program::Ref entry;
    std::vector<std::uint8_t> value;

    bool operator==(const Item&) const = default;
};

// What of an item's value is a result: everything but what an execution on
// compiled code does not leave (own/own_host.hpp), namely
// - of a behaviour's flags EXECUTEDLASTFRAME,
// - of a link's TRIGGEREDTHISFRAME,
// - of a graph's delayed list the order: all links that are due open their
//   ports and do nothing else, whichever comes first.
// Two executions agree when these do.
std::vector<std::uint8_t> result_of(ItemKind kind, std::span<const std::uint8_t> value);

// The positions of a root's mirror, in order. Empty when `root` is not a
// valid behaviour.
std::vector<ItemRef> walk(const program::Module& m, program::BehaviorId root);

// The mirror of a root script. nullopt when `root` is not a valid behaviour
// or not registered in `store` (Store::add_script). The store follows the
// edits (Store::sync), so the mirror is there after an edit too.
std::optional<std::vector<Item>> mirror(const program::Module& m, const Store& store,
                                        program::BehaviorId root);

// The value of one position of walk(), as mirror() gives it: what the oracle
// replay compares when it looks at a few items only.
std::vector<std::uint8_t> item_value(const program::Module& m, const Store& store, const ItemRef& item);

// The inverse of one item's value: writes `value` (encoded as mirror() gives
// it) into the state of the entry at `item`, a position of walk(). Raw
// writes, no propagation and no CK refusals: this loads a state someone else
// listed (the oracle trace of Ballanced, a saved mirror). True when the value
// was taken: an empty value at a position without state, or a value of the
// right form at a position with state. False, with nothing changed, for a
// value of the wrong length, flag bits outside the state mask, a
// bookkeeping position (spec section 8.2, kind 7) that is not in its list
// (0xFFFFFFFF or out of range), or a value at a position without state and
// the other way round.
bool load_item(const program::Module& m, Store& store, const ItemRef& item, std::span<const std::uint8_t> value);

}  // namespace reck2::state
