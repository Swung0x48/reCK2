#pragma once

// Local calls (docs/spec/lean-code.md sections 2 and 11): which calls touch only
// the called block's own part of the script's graph state, and what of it they
// may change.
//
// The block table says it of a kind of block (block_table.hpp, the trait
// Local). A row speaks of the prototype's own function and of those it lists: a
// block with another one makes an opaque call, as does a block of a prototype
// version without a row.
//
// The read side: a call that reaches an operation function reading behaviour
// or script state is opaque too, whatever its row (the operation table,
// reads_script_state). So is one that reaches an operation, or reads through
// an input parameter, of another root: a local call stays within its script.
//
// The replay's check uses this now; compiled code does not, since generic
// code assumes nothing of any call.

#include <cstdint>
#include <optional>
#include <vector>

#include "reck2/lean/block_table.hpp"
#include "reck2/program/flags.hpp"
#include "reck2/program/ids.hpp"
#include "reck2/program/program.hpp"
#include "reck2/state/mirror.hpp"
#include "reck2/value/values.hpp"

namespace reck2::lean {

// The table's row for the function `block` has installed, or nullptr: the block
// reports the row's GUID and version, and its function is the one the prototype
// of that GUID gives, or a host function that the row lists by `name`, which
// whoever installed it knows (interp::KernelRegistry::host_name); nullptr:
// nobody can name it.
const BlockRow* signature_of(const program::Module& m, program::BehaviorId block, const char* name);

// The operation table: whether an operation function registered under the
// operation GUID `operation` reads behaviour or script state.
bool reads_script_state(program::Guid operation);

// The operations a call of `block`, which has `row`, reaches: the one its own function runs
// (the trait RunsOp; nullopt when that cannot be told), then those behind
// its input parameters and target (Reach::operations), by operation GUID.
std::vector<std::optional<program::Guid>> operations_reached(const program::Module& m, const value::Values& values,
                                                             program::BehaviorId block, const BlockRow& row);

// Whether a call of `block`, which has `row`, is a local call (definition 2):
// the row says so, no operation it reaches is in the operation table or cannot be told, and
// the operations and the inputs on the way to them belong to the block's root.
bool local_block(const program::Module& m, const value::Values& values, program::BehaviorId block, const BlockRow& row);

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
    std::vector<program::Ref> entries;             // everything but the block itself
    std::vector<program::OperationId> operations;  // the operations of the outputs read
    std::vector<program::ParamInId> inputs;        // the inputs read on the way: shared ones, the operations' own
};

Reach reach(const program::Module& m, const value::Values& values, program::BehaviorId block);

// Whether a local call may leave `item` of a mirror changed. `changed` are
// the state bits that differ, read only for the block's own flags item.
bool may_change(const Reach& r, const state::ItemRef& item, std::uint32_t changed);

}  // namespace reck2::lean
