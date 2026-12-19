#pragma once

// The graph state mirror (docs/spec/graph-bytecode.md section 8.2): the state
// of one root script listed item by item in a fixed order, one value per item.
// It is the common language with Ballanced: its exporter lists the same items
// in the same order, so the two compare item by item.

#include <cstdint>
#include <optional>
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
// it: possibly empty or stale), and the behaviour whose item it is.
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

// The positions of a root's mirror, in order. Empty when `root` is not a
// valid behaviour.
std::vector<ItemRef> walk(const program::Module& m, program::BehaviorId root);

// The mirror of a root script. nullopt when the root has no block in `store`
// or its program changed since the block was built (the structure version
// differs).
std::optional<std::vector<Item>> mirror(const program::Module& m, const Store& store,
                                        program::BehaviorId root);

}  // namespace reck2::state
