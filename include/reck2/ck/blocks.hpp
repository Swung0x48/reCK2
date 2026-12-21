#pragma once

// RealBlocks (docs/impl/n1-handles.md, the rules of the round): the building
// blocks whose unchanged source is compiled into this build. A row names the
// source file, its declaration function, the block's own rule and, for a block
// whose callback swaps its function (H7), the functions it may swap in, by
// name; the GUID, version and everything else come from the declaration
// itself.

#include <cstdint>
#include <memory>
#include <optional>
#include <span>

#include "CKAll.h"
#include "reck2/program/ids.hpp"
#include "reck2/vm/vm.hpp"

namespace reck2::ck {

// A function of a block's source, named for the report, with what it takes
// for granted beyond its row's rule (RealBlock::ready, the same contract);
// nullptr: nothing more.
struct NamedFunction {
    const char* name;
    CKBEHAVIORFCT function;
    bool (*ready)(vm::Vm& vm, program::BehaviorId block) = nullptr;
};

struct RealBlock {
    const char* source;              // path under the BuildingBlocks checkout
    CKObjectDeclaration* (*fill)();  // the source's FillBehavior...Decl
    // What the block's code takes for granted beyond what a caller checks
    // for every block (n1-handles.md H5): a parameter it dereferences without
    // a test, a variable it does not initialise before reading a value into
    // it, the size of the variable a value is copied into. True when the
    // block's state in `vm` gives it all that; nullptr for a block that needs
    // nothing more. Reads the store only, before the call: an input whose
    // source is an operation's output shows the value of the operation's last
    // evaluation, not the one the call will read (H8). Where a fresh value
    // could make the code fail (a divisor of 0, which reaches the world), the
    // rule refuses such an input; elsewhere (Test's and Mini Calculator's
    // operator, the ends of strings) the value the call reads is CK's own, from
    // the record or from a listed operation function, so it is not covered.
    bool (*ready)(vm::Vm& vm, program::BehaviorId block);
    // The functions of the block that may run: those its callback may give
    // it (SetFunction), the prototype's among them, each read for the rule
    // above; empty for a block of which only the prototype's function runs.
    std::span<const NamedFunction> functions;
    // What else the block reads from outside its graph, beyond its row's
    // rule (H9; Needs, or-ed): the replay runs it only where the trace
    // records that. Before the two flags below, so that a row that leaves a
    // value out cannot turn a flag into a mask.
    std::uint32_t needs = 0;
    // The block keeps state in its locals of an opaque type that the trace
    // records only the length of (Calculator's parse tree): the replay
    // never loads those, and drops the block to the replay kernel when the
    // record changes any of its locals (docs/spec/oracle-trace.md 8, the
    // load). A block with such a local and without this stays on the replay
    // kernel (the opaque gate).
    bool own_state = false;
    // That state is what its load callback computes from its locals and
    // parameter types alone (Op: DoOp.cpp DoOperaCallBack, the operation
    // function GetOperationFunction finds for locals 1 and 2), so sending
    // CKM_BEHAVIORLOAD again rebuilds it after a rewrite of its root.
    bool state_from_load = false;
};

// RealBlock::needs.
namespace needs {
// The frame time, CKBehaviorContext::DeltaTime (Delayer, Timer, Per Second,
// Linear Progression).
inline constexpr std::uint32_t FrameTime = 1u << 0;
// The messages its owner received last frame, CKBeObject::GetLastFrameMessage
// (Switch On Message).
inline constexpr std::uint32_t LastFrameMessages = 1u << 1;
}  // namespace needs

std::span<const RealBlock> real_blocks();

// RealOperations (H8): the functions of the standard operation library that
// may run, each read against its source, with what it takes for granted
// beyond what a caller checks for every call (the same contract as
// RealBlock::ready, on the parameters the function is called with: its
// result and two inputs); nullptr: nothing more. Every other function of the
// library stays on the replay's playback: most reach the world (objects,
// scenes, sounds, the time manager), and six draw from the C runtime's rand.
struct RealOperation {
    const char* name;
    CK_PARAMETEROPERATION function;
    bool (*ready)(vm::Vm& vm, program::ParamId res, program::ParamInId p1, program::ParamInId p2) = nullptr;
};

// The entry RealOperations gives `function`; nullptr when it lists none.
const RealOperation* real_operation(CK_PARAMETEROPERATION function);

// The entry a row gives `function`; nullptr when the row does not list it.
const NamedFunction* named_function(const RealBlock& block, CKBEHAVIORFCT function);

// Whether `function` may run as a block of the row whose prototype is
// `proto`: one the row lists, or the prototype's for a row that lists none.
bool runs(const RealBlock& block, CKBehaviorPrototype& proto, CKBEHAVIORFCT function);

// A block's declaration and the prototype created from it.
struct Declared {
    const RealBlock* block = nullptr;
    std::unique_ptr<CKObjectDeclaration> declaration;
    std::unique_ptr<CKBehaviorPrototype> prototype;
};

// Runs the block's declaration function, then creates its prototype the way CK
// does on first use. std::nullopt if either function fails.
std::optional<Declared> declare(const RealBlock& block);

}  // namespace reck2::ck
