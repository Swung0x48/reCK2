#pragma once

// Signatures (docs/spec/lean-code.md section 11, docs/impl/n3-compile.md
// C3): which calls are local calls (section 2, definition 2), and what a
// local call may change in the script's graph state.
//
// A row is a prototype version whose execute function was read at the
// pinned BuildingBlocks commit and touches only the called block's own part
// of the graph state. A row covers the prototype's own function only: a block
// whose function is another one (a host function, one a load callback put in)
// makes an opaque call, as does a block of a prototype version without a row.

#include <cstdint>
#include <span>
#include <vector>

#include "reck2/program/flags.hpp"
#include "reck2/program/ids.hpp"
#include "reck2/program/program.hpp"
#include "reck2/state/mirror.hpp"
#include "reck2/value/values.hpp"

namespace reck2::lean {

struct Signature {
    const char* name;  // the prototype's name, for reports
    program::Guid guid;
    std::uint32_t version;
};

// The table, one row per local prototype version.
std::span<const Signature> signatures();

// The row that makes a call of `block` a local call, or nullptr: the block
// reports the row's GUID and version and its function is the one the
// prototype of that GUID gives.
const Signature* signature_of(const program::Module& m, program::BehaviorId block);

// The state bits of its own flags a local call may change (definition 2:
// ACTIVE and WAITSFORMESSAGE; RESERVED0, "in the stack", is the scheduler's).
inline constexpr std::uint32_t OwnFlagBits =
    program::behavior_flags::Active | program::behavior_flags::WaitsForMessage;

// What a local call of `block` may change, from the structure: the block's
// own flags (OwnFlagBits only); its inputs and outputs; its input parameters
// and its target parameter (their enable bits); its output and local
// parameters; the outputs of the operations its input parameters and target
// read through their real sources, and of the operations those read, on
// down (reading an operation output evaluates it); and every destination of
// those parameters, on down (an output's write propagates).
struct Reach {
    program::BehaviorId block;
    std::vector<program::Ref> entries;  // everything but the block itself
};

Reach reach(const program::Module& m, const value::Values& values, program::BehaviorId block);

// Whether a local call may leave `item` of a mirror changed. `changed` are
// the state bits that differ, read only for the block's own flags item.
bool may_change(const Reach& r, const state::ItemRef& item, std::uint32_t changed);

}  // namespace reck2::lean
