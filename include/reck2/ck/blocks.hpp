#pragma once

// RealBlocks (docs/impl/n1-handles.md, the rules of the round): the building
// blocks whose unchanged source is compiled into this build. A row names the
// source file, its declaration function, the block's own rule and, for a block
// whose callback swaps its function (H7), the functions it may swap in, by
// name; the GUID, version and everything else come from the declaration
// itself.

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
    // nothing more. Reads the store only (no operation is evaluated).
    bool (*ready)(vm::Vm& vm, program::BehaviorId block);
    // The functions of the block that may run: those its callback may give
    // it (SetFunction), the prototype's among them, each read for the rule
    // above; empty for a block of which only the prototype's function runs.
    std::span<const NamedFunction> functions;
    // The block keeps state in its locals of an opaque type that the trace
    // records only the length of (Calculator's parse tree): the replay
    // never loads those, and drops the block to the replay kernel when the
    // record changes any of its locals (docs/spec/oracle-trace.md 8, the
    // load). A block with such a local and without this stays on the replay
    // kernel (the opaque gate).
    bool own_state = false;
};

std::span<const RealBlock> real_blocks();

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
